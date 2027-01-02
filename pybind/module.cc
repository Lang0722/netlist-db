// The Python module `netlist_db.netlist_db`. Only `netlist_db/__init__.py` calls
// it: the names of the arguments, their defaults and the documents are there,
// and each function here takes all its arguments by position. `load` gives a
// `Netlist`, whose methods ask the queries of the engine (src/query/) and
// return the JSON that the engine writes. A query error is a JSON object
// `{"error": {"kind", "message", "suggestions"}}` (a name that was not found
// has `what` and `name` beside them), never an exception; the kind `internal`
// is an exception of the standard library in the engine (out of memory).
// `load` raises `OSError` when the top file cannot be read, `ValueError` for a
// bad option and `RuntimeError` for an exception of the engine; an argument of
// the wrong type raises `TypeError`. The engine runs without the GIL. This file
// is a boundary between C++ and a C caller: it catches the exceptions of the
// standard library there.
//
// The module uses the limited API of CPython 3.10 (CMake defines
// Py_LIMITED_API), so one build serves CPython 3.10 and later.
#define PY_SSIZE_T_CLEAN
#include <Python.h>

#include <algorithm>
#include <cstdint>
#include <exception>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "query/analyses.h"
#include "query/answers.h"
#include "query/devices.h"
#include "query/diagnostics.h"
#include "query/element_info.h"
#include "query/instances_of.h"
#include "query/json.h"
#include "query/level_info.h"
#include "query/net_info.h"
#include "query/net_summary.h"
#include "query/resolve_element.h"
#include "query/resolve_model.h"
#include "query/resolve_param.h"
#include "query/session.h"
#include "query/subckts.h"
#include "query/summary.h"
#include "query/trace_net.h"
#include "query/trace_signal.h"

using namespace spice::query;
using spice::LibOverride;
using spice::TitleLine;

namespace {

// ------------------------------------------------------------ arguments

// The UTF-8 bytes of a str, which holds them
struct Text {
    const char* bytes = nullptr; // null for None
    Py_ssize_t size = 0;

    bool given() const { return bytes != nullptr; }
    std::string_view view() const { return {bytes, static_cast<std::size_t>(size)}; }
};

// The converters (`O&`) of a str, and of a str or None, to the Text at `text`:
// 0 with a Python exception for another type
int to_text(PyObject* value, void* text) {
    if (!PyUnicode_Check(value)) {
        PyErr_Format(PyExc_TypeError, "%R is not a str", value);
        return 0;
    }
    auto* out = static_cast<Text*>(text);
    out->bytes = PyUnicode_AsUTF8AndSize(value, &out->size);
    return out->given() ? 1 : 0;
}

int to_text_or_none(PyObject* value, void* text) {
    return value == Py_None ? 1 : to_text(value, text);
}

// The converter of an int or None to the Number at `number`
struct Number {
    bool is_given = false;
    long long value = 0;
};

int to_number_or_none(PyObject* value, void* number) {
    if (value == Py_None) return 1;
    auto* out = static_cast<Number*>(number);
    out->is_given = true;
    out->value = PyLong_AsLongLong(value);
    return PyErr_Occurred() == nullptr ? 1 : 0;
}

// Adds the strs of a list to `texts`; false with a Python exception for an item of another type
bool read_texts(PyObject* list, std::vector<std::string>& texts) {
    for (Py_ssize_t k = 0; k < PyList_Size(list); ++k) {
        Text text;
        if (to_text(PyList_GetItem(list, k), &text) == 0) return false;
        texts.emplace_back(text.view());
    }
    return true;
}

// A number of steps; one past the range of the engine has no bound
bool read_depth(long long asked, std::uint32_t& depth, QueryError& error) {
    if (asked < 0) return bad_argument(error, "depth " + std::to_string(asked) + " is negative");
    depth = static_cast<std::uint32_t>(std::min<long long>(asked, UINT32_MAX));
    return true;
}

// The page of `limit` items after `cursor` (None: the first page); false with
// `error` for a negative limit
bool read_page(long long limit, const Text& cursor, Page& page, QueryError& error) {
    if (limit < 0) return bad_argument(error, "limit " + std::to_string(limit) + " is negative");
    page.limit = static_cast<std::size_t>(limit);
    page.has_cursor = cursor.given();
    page.cursor = std::string(cursor.view());
    return true;
}

// ------------------------------------------------------------ the netlist

struct NetlistObject {
    PyObject ob_base;
    Session* session; // owned
};

const Session& session_of(PyObject* netlist) {
    return *reinterpret_cast<NetlistObject*>(netlist)->session;
}

void netlist_dealloc(PyObject* netlist) {
    PyTypeObject* type = Py_TYPE(netlist);
    delete reinterpret_cast<NetlistObject*>(netlist)->session;
    PyObject_Free(netlist);
    Py_DECREF(type);
}

// The str of the UTF-8 `text`, a bad byte as U+FFFD
PyObject* str_of(std::string_view text) {
    return PyUnicode_DecodeUTF8(text.data(), static_cast<Py_ssize_t>(text.size()), "replace");
}

// The JSON of the answer of `ask(error, json)`, which sets `json` and returns
// true or sets `error`, or the JSON of the error (`internal` for an exception
// of the engine). Asked without the GIL.
template <class Ask>
PyObject* reply(Ask ask) {
    std::string json;
    Py_BEGIN_ALLOW_THREADS
    try {
        QueryError error;
        if (!ask(error, json)) json = to_json(error);
    } catch (const std::exception& bug) {
        json = internal_error_json(bug.what());
    }
    Py_END_ALLOW_THREADS
    return str_of(json);
}

PyObject* netlist_summary(PyObject* self, PyObject*) {
    return reply([&](QueryError&, std::string& json) {
        json = to_json(summary(session_of(self)));
        return true;
    });
}

// (level or None, limit, cursor)
PyObject* netlist_diagnostics(PyObject* self, PyObject* args) {
    Text level;
    long long limit = 0;
    Text cursor;
    if (!PyArg_ParseTuple(args, "O&LO&", to_text_or_none, &level, &limit, to_text_or_none,
                          &cursor)) {
        return nullptr;
    }
    return reply([&](QueryError& error, std::string& json) {
        Page page;
        DiagLevel only = DiagLevel::Error;
        Paged<DiagnosticRow> rows;
        if (!read_page(limit, cursor, page, error) ||
            (level.given() && !read_level(level.view(), only, error)) ||
            !diagnostics(session_of(self), level.given() ? &only : nullptr, page, rows, error)) {
            return false;
        }
        json = to_json(rows);
        return true;
    });
}

// (limit, cursor)
PyObject* netlist_analyses(PyObject* self, PyObject* args) {
    long long limit = 0;
    Text cursor;
    if (!PyArg_ParseTuple(args, "LO&", &limit, to_text_or_none, &cursor)) return nullptr;
    return reply([&](QueryError& error, std::string& json) {
        Page page;
        Analyses lines;
        if (!read_page(limit, cursor, page, error) ||
            !analyses(session_of(self), page, lines, error)) {
            return false;
        }
        json = to_json(lines);
        return true;
    });
}

// (filter or None, sort, limit, cursor)
PyObject* netlist_list_subckts(PyObject* self, PyObject* args) {
    Text filter;
    Text sort;
    long long limit = 0;
    Text cursor;
    if (!PyArg_ParseTuple(args, "O&O&LO&", to_text_or_none, &filter, to_text, &sort, &limit,
                          to_text_or_none, &cursor)) {
        return nullptr;
    }
    return reply([&](QueryError& error, std::string& json) {
        Page page;
        SubcktSort order;
        Paged<SubcktRow> rows;
        if (!read_page(limit, cursor, page, error) ||
            !read_subckt_sort(sort.view(), order, error) ||
            !list_subckts(session_of(self), filter.view(), order, page, rows, error)) {
            return false;
        }
        json = to_json(rows);
        return true;
    });
}

// (name, limit, cursor): a query about the subckt `name`, or about the instance of that path
template <class Answer, bool (*query)(const Session&, std::string_view, const Page&, Answer&,
                                      QueryError&)>
PyObject* netlist_by_name(PyObject* self, PyObject* args) {
    Text name;
    long long limit = 0;
    Text cursor;
    if (!PyArg_ParseTuple(args, "O&LO&", to_text, &name, &limit, to_text_or_none, &cursor)) {
        return nullptr;
    }
    return reply([&](QueryError& error, std::string& json) {
        Page page;
        Answer answer;
        if (!read_page(limit, cursor, page, error) ||
            !query(session_of(self), name.view(), page, answer, error)) {
            return false;
        }
        json = to_json(answer);
        return true;
    });
}

// (path, kind or None, limit, cursor, nets): `nets` is a list of strs, empty for every device
PyObject* netlist_devices(PyObject* self, PyObject* args) {
    Text path;
    Text kind;
    long long limit = 0;
    Text cursor;
    PyObject* nets = nullptr;
    if (!PyArg_ParseTuple(args, "O&O&LO&O!", to_text, &path, to_text_or_none, &kind, &limit,
                          to_text_or_none, &cursor, &PyList_Type, &nets)) {
        return nullptr;
    }
    std::vector<std::string> on;
    if (!read_texts(nets, on)) return nullptr;
    return reply([&](QueryError& error, std::string& json) {
        Page page;
        Devices rows;
        if (!read_page(limit, cursor, page, error) ||
            !devices(session_of(self), path.view(), kind.view(), on, page, rows, error)) {
            return false;
        }
        json = to_json(rows);
        return true;
    });
}

// (path): a query about the element at `path`
template <class Answer, bool (*query)(const Session&, std::string_view, Answer&, QueryError&)>
PyObject* netlist_by_path(PyObject* self, PyObject* args) {
    Text path;
    if (!PyArg_ParseTuple(args, "O&", to_text, &path)) return nullptr;
    return reply([&](QueryError& error, std::string& json) {
        Answer answer;
        if (!query(session_of(self), path.view(), answer, error)) return false;
        json = to_json(answer);
        return true;
    });
}

// (scope_path, name)
PyObject* netlist_resolve_param(PyObject* self, PyObject* args) {
    Text scope_path;
    Text name;
    if (!PyArg_ParseTuple(args, "O&O&", to_text, &scope_path, to_text, &name)) return nullptr;
    return reply([&](QueryError& error, std::string& json) {
        Resolved value;
        if (!resolve_param(session_of(self), scope_path.view(), name.view(), value, error)) {
            return false;
        }
        json = to_json(value);
        return true;
    });
}

// (path, names, limit, cursor): `names` is a list of strs, empty for each name
PyObject* netlist_resolve_model(PyObject* self, PyObject* args) {
    Text path;
    PyObject* names = nullptr;
    long long limit = 0;
    Text cursor;
    if (!PyArg_ParseTuple(args, "O&O!LO&", to_text, &path, &PyList_Type, &names, &limit,
                          to_text_or_none, &cursor)) {
        return nullptr;
    }
    std::vector<std::string> wanted;
    if (!read_texts(names, wanted)) return nullptr;
    return reply([&](QueryError& error, std::string& json) {
        Page page;
        ModelParams params;
        if (!read_page(limit, cursor, page, error) ||
            !resolve_model(session_of(self), path.view(), wanted, page, params, error)) {
            return false;
        }
        json = to_json(params);
        return true;
    });
}

// (scope_path, net, view, limit, cursor)
PyObject* netlist_net_info(PyObject* self, PyObject* args) {
    Text scope_path;
    Text net;
    Text view;
    long long limit = 0;
    Text cursor;
    if (!PyArg_ParseTuple(args, "O&O&O&LO&", to_text, &scope_path, to_text, &net, to_text, &view,
                          &limit, to_text_or_none, &cursor)) {
        return nullptr;
    }
    return reply([&](QueryError& error, std::string& json) {
        Page page;
        NetView in_view;
        NetInfo info;
        if (!read_page(limit, cursor, page, error) ||
            !read_net_view(view.view(), in_view, error) ||
            !net_info(session_of(self), scope_path.view(), net.view(), in_view, page, info,
                      error)) {
            return false;
        }
        json = to_json(info);
        return true;
    });
}

// (scope_path, net, direction, depth, limit, cursor)
PyObject* netlist_trace_net(PyObject* self, PyObject* args) {
    Text scope_path;
    Text net;
    Text direction;
    long long depth = 0;
    long long limit = 0;
    Text cursor;
    if (!PyArg_ParseTuple(args, "O&O&O&LLO&", to_text, &scope_path, to_text, &net, to_text,
                          &direction, &depth, &limit, to_text_or_none, &cursor)) {
        return nullptr;
    }
    return reply([&](QueryError& error, std::string& json) {
        Page page;
        std::uint32_t steps = 0;
        TraceDir way;
        NetTrace trace;
        if (!read_depth(depth, steps, error) || !read_page(limit, cursor, page, error) ||
            !read_trace_dir(direction.view(), way, error) ||
            !trace_net(session_of(self), scope_path.view(), net.view(), way, steps, page, trace,
                       error)) {
            return false;
        }
        json = to_json(trace);
        return true;
    });
}

// (scope_path, net, direction, to or None, depth or None, registers, limit, cursor)
PyObject* netlist_trace_signal(PyObject* self, PyObject* args) {
    Text scope_path;
    Text net;
    Text direction;
    Text to;
    Number depth;
    Text registers;
    long long limit = 0;
    Text cursor;
    if (!PyArg_ParseTuple(args, "O&O&O&O&O&O&LO&", to_text, &scope_path, to_text, &net, to_text,
                          &direction, to_text_or_none, &to, to_number_or_none, &depth, to_text,
                          &registers, &limit, to_text_or_none, &cursor)) {
        return nullptr;
    }
    return reply([&](QueryError& error, std::string& json) {
        Page page;
        SignalTraceOptions options;
        SignalTraceInfo trace;
        options.to = to.view();
        options.has_depth = depth.is_given;
        if (!read_depth(depth.value, options.depth, error) ||
            !read_page(limit, cursor, page, error) ||
            !read_signal_dir(direction.view(), options.direction, error) ||
            !read_register_rule(registers.view(), options.through_registers, error) ||
            !trace_signal(session_of(self), scope_path.view(), net.view(), options, page, trace,
                          error)) {
            return false;
        }
        json = to_json(trace);
        return true;
    });
}

// (scope_path, net, limit, cursor)
PyObject* netlist_net_summary(PyObject* self, PyObject* args) {
    Text scope_path;
    Text net;
    long long limit = 0;
    Text cursor;
    if (!PyArg_ParseTuple(args, "O&O&LO&", to_text, &scope_path, to_text, &net, &limit,
                          to_text_or_none, &cursor)) {
        return nullptr;
    }
    return reply([&](QueryError& error, std::string& json) {
        Page page;
        NetSummary found;
        if (!read_page(limit, cursor, page, error) ||
            !net_summary(session_of(self), scope_path.view(), net.view(), page, found, error)) {
            return false;
        }
        json = to_json(found);
        return true;
    });
}

PyMethodDef netlist_methods[] = {
    {"summary", netlist_summary, METH_NOARGS, nullptr},
    {"diagnostics", netlist_diagnostics, METH_VARARGS, nullptr},
    {"analyses", netlist_analyses, METH_VARARGS, nullptr},
    {"devices", netlist_devices, METH_VARARGS, nullptr},
    {"list_subckts", netlist_list_subckts, METH_VARARGS, nullptr},
    {"subckt_info", netlist_by_name<SubcktInfo, subckt_info>, METH_VARARGS, nullptr},
    {"subckt_text", netlist_by_name<SubcktText, subckt_text>, METH_VARARGS, nullptr},
    {"instances_of", netlist_by_name<Paged<InstanceRef>, instances_of>, METH_VARARGS, nullptr},
    {"element_info", netlist_by_path<ElementInfo, element_info>, METH_VARARGS, nullptr},
    {"resolve_param", netlist_resolve_param, METH_VARARGS, nullptr},
    {"resolve_element", netlist_by_path<ElementParams, resolve_element>, METH_VARARGS, nullptr},
    {"resolve_model", netlist_resolve_model, METH_VARARGS, nullptr},
    {"net_info", netlist_net_info, METH_VARARGS, nullptr},
    {"trace_net", netlist_trace_net, METH_VARARGS, nullptr},
    {"trace_signal", netlist_trace_signal, METH_VARARGS, nullptr},
    {"net_summary", netlist_net_summary, METH_VARARGS, nullptr},
    {"level_info", netlist_by_name<LevelInfo, level_info>, METH_VARARGS, nullptr},
    {nullptr, nullptr, 0, nullptr},
};

PyType_Slot netlist_slots[] = {
    {Py_tp_doc, const_cast<char*>("A loaded netlist.")},
    {Py_tp_dealloc, reinterpret_cast<void*>(netlist_dealloc)},
    {Py_tp_methods, netlist_methods},
    {0, nullptr},
};

PyType_Spec netlist_spec = {
    "netlist_db.netlist_db.Netlist",
    sizeof(NetlistObject),
    0,
    Py_TPFLAGS_DEFAULT | Py_TPFLAGS_DISALLOW_INSTANTIATION,
    netlist_slots,
};

// ------------------------------------------------------------ the load

// What the module keeps
struct ModuleState {
    PyObject* netlist_type;
};

ModuleState& state_of(PyObject* module) {
    return *static_cast<ModuleState*>(PyModule_GetState(module));
}

// (path, top or None, lib_override, title_line): the paths are bytes, as the
// file system has them, and `lib_override` is a list of tuples
// (file, from_section, to_section)
PyObject* module_load(PyObject* module, PyObject* args) {
    const char* path = nullptr;
    Text top;
    PyObject* overrides = nullptr;
    const char* title_line = nullptr;
    if (!PyArg_ParseTuple(args, "yO&O!s", &path, to_text_or_none, &top, &PyList_Type, &overrides,
                          &title_line)) {
        return nullptr;
    }
    LoadOptions options;
    options.path = path;
    options.has_top = top.given();
    options.top = std::string(top.view());
    for (Py_ssize_t k = 0; k < PyList_Size(overrides); ++k) {
        const char* file = nullptr;
        const char* from = nullptr;
        const char* to = nullptr;
        if (!PyArg_ParseTuple(PyList_GetItem(overrides, k), "yss", &file, &from, &to)) {
            return nullptr;
        }
        options.lib_overrides.push_back(LibOverride{file, from, to});
    }
    const std::string_view word = title_line;
    if (word == "auto") {
        options.title_line = TitleLine::Auto;
    } else if (word == "yes") {
        options.title_line = TitleLine::Yes;
    } else if (word == "no") {
        options.title_line = TitleLine::No;
    } else {
        PyErr_Format(PyExc_ValueError, "title_line `%s` is not one of `auto`, `yes`, `no`",
                     title_line);
        return nullptr;
    }
    LoadError error;
    std::unique_ptr<Session> session;
    bool failed = false;
    std::string bug;
    Py_BEGIN_ALLOW_THREADS
    try {
        session = Session::load(options, error);
    } catch (const std::exception& thrown) {
        failed = true;
        bug = thrown.what();
    }
    Py_END_ALLOW_THREADS
    if (failed) {
        PyObject* message = str_of("internal error while loading: internal error: " + bug);
        if (message == nullptr) return nullptr;
        PyErr_SetObject(PyExc_RuntimeError, message);
        Py_DECREF(message);
        return nullptr;
    }
    if (session == nullptr) {
        PyObject* message = str_of(error.message);
        if (message == nullptr) return nullptr;
        PyErr_SetObject(error.kind == LoadError::Kind::Io ? PyExc_OSError : PyExc_ValueError,
                        message);
        Py_DECREF(message);
        return nullptr;
    }
    auto* type = reinterpret_cast<PyTypeObject*>(state_of(module).netlist_type);
    PyObject* netlist = PyType_GenericAlloc(type, 0);
    if (netlist == nullptr) return nullptr;
    reinterpret_cast<NetlistObject*>(netlist)->session = session.release();
    return netlist;
}

// ------------------------------------------------------------ the module

PyMethodDef module_methods[] = {
    {"load", module_load, METH_VARARGS, nullptr},
    {nullptr, nullptr, 0, nullptr},
};

int module_exec(PyObject* module) {
    PyObject* type = PyType_FromSpec(&netlist_spec);
    if (type == nullptr) return -1;
    state_of(module).netlist_type = type;
    return PyModule_AddObjectRef(module, "Netlist", type);
}

int module_traverse(PyObject* module, visitproc visit, void* arg) {
    Py_VISIT(state_of(module).netlist_type);
    return 0;
}

int module_clear(PyObject* module) {
    Py_CLEAR(state_of(module).netlist_type);
    return 0;
}

void module_free(void* module) { module_clear(static_cast<PyObject*>(module)); }

PyModuleDef_Slot module_slots[] = {
    {Py_mod_exec, reinterpret_cast<void*>(module_exec)},
    {0, nullptr},
};

PyModuleDef module_def = {
    PyModuleDef_HEAD_INIT,
    "netlist_db",
    "A loaded netlist and its queries; each answer is the JSON that the engine writes.",
    sizeof(ModuleState),
    module_methods,
    module_slots,
    module_traverse,
    module_clear,
    module_free,
};

} // namespace

PyMODINIT_FUNC PyInit_netlist_db() { return PyModuleDef_Init(&module_def); }
