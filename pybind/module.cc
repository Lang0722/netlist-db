// The Python module `netlist_db.netlist_db`. `load` gives a `Netlist`, whose
// methods ask the queries of the engine (src/query/) and return the JSON that
// the engine writes, which `netlist_db/__init__.py` turns into a `dict`. A
// query error is a JSON object `{"error": {"kind", "message", "suggestions"}}`
// (a name that was not found has `what` and `name` beside them), never an
// exception; the kind `internal` is an exception of the standard library in
// the engine (out of memory). `load` raises `OSError` when the top file cannot
// be read, `ValueError` for a bad option and `RuntimeError` for an exception
// of the engine; an argument of the wrong type raises `TypeError`. The engine
// runs without the GIL. This file is a boundary between C++ and a C caller:
// it catches the exceptions of the standard library there, as c_api.cc does.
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

#include "query/answers.h"
#include "query/diagnostics.h"
#include "query/element_info.h"
#include "query/instances_of.h"
#include "query/json.h"
#include "query/net_info.h"
#include "query/resolve_element.h"
#include "query/resolve_model.h"
#include "query/resolve_param.h"
#include "query/session.h"
#include "query/subckts.h"
#include "query/summary.h"
#include "query/trace_net.h"

using namespace spice::query;
using spice::LibOverride;
using spice::TitleLine;

namespace {

// ------------------------------------------------------------ arguments

// `PyArg_ParseTupleAndKeywords` with the keywords `keywords`, null-terminated
template <class... Out>
bool parse(PyObject* args, PyObject* kwargs, const char* format, const char** keywords,
           Out... out) {
    return PyArg_ParseTupleAndKeywords(args, kwargs, format, const_cast<char**>(keywords),
                                       out...) != 0;
}

// The UTF-8 bytes of the str `value`, which live as long as it; false with a
// Python exception
bool text_of(PyObject* value, const char* name, std::string_view& text) {
    if (!PyUnicode_Check(value)) {
        PyErr_Format(PyExc_TypeError, "argument '%s' must be str", name);
        return false;
    }
    Py_ssize_t size = 0;
    const char* bytes = PyUnicode_AsUTF8AndSize(value, &size);
    if (bytes == nullptr) return false;
    text = std::string_view(bytes, static_cast<std::size_t>(size));
    return true;
}

// `text_of` for a str or None (`has` false)
bool optional_text(PyObject* value, const char* name, bool& has, std::string_view& text) {
    has = value != Py_None;
    return !has || text_of(value, name, text);
}

// The bytes of the path `value` (str, bytes or os.PathLike) as the file
// system has them; false with a Python exception
bool path_of(PyObject* value, std::string& path) {
    PyObject* bytes = nullptr;
    if (PyUnicode_FSConverter(value, &bytes) == 0) return false;
    char* data = nullptr;
    Py_ssize_t size = 0;
    const bool read = PyBytes_AsStringAndSize(bytes, &data, &size) == 0;
    if (read) path.assign(data, static_cast<std::size_t>(size));
    Py_DECREF(bytes);
    return read;
}

// The strs of the iterable `value` (None: none); false with a Python
// exception
bool texts_of(PyObject* value, const char* name, std::vector<std::string>& texts) {
    if (value == Py_None) return true;
    if (PyUnicode_Check(value)) {
        PyErr_Format(PyExc_TypeError, "argument '%s' must be a list of str, not a str", name);
        return false;
    }
    PyObject* items = PyObject_GetIter(value);
    if (items == nullptr) return false;
    bool read = true;
    PyObject* item = nullptr;
    while (read && (item = PyIter_Next(items)) != nullptr) {
        std::string_view text;
        read = text_of(item, name, text);
        if (read) texts.emplace_back(text);
        Py_DECREF(item);
    }
    Py_DECREF(items);
    return read && PyErr_Occurred() == nullptr;
}

// The page after `cursor` (None: the first page); false with a Python
// exception. Its limit is set by `set_limit`.
bool page_of(PyObject* cursor, Page& page) {
    std::string_view text;
    if (!optional_text(cursor, "cursor", page.has_cursor, text)) return false;
    page.cursor = std::string(text);
    return true;
}

// False with `error` for a negative `limit`
bool set_limit(long long limit, Page& page, QueryError& error) {
    if (limit < 0) return bad_argument(error, "limit " + std::to_string(limit) + " is negative");
    page.limit = static_cast<std::size_t>(limit);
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

PyObject* netlist_diagnostics(PyObject* self, PyObject* args, PyObject* kwargs) {
    static const char* keywords[] = {"level", "limit", "cursor", nullptr};
    PyObject* level = Py_None;
    long long limit = 50;
    PyObject* cursor = Py_None;
    bool has_level = false;
    std::string_view level_text;
    Page page;
    if (!parse(args, kwargs, "|OLO:diagnostics", keywords, &level, &limit, &cursor) ||
        !optional_text(level, "level", has_level, level_text) || !page_of(cursor, page)) {
        return nullptr;
    }
    return reply([&](QueryError& error, std::string& json) {
        DiagLevel only = DiagLevel::Error;
        Paged<DiagnosticRow> rows;
        if (!set_limit(limit, page, error) ||
            (has_level && !read_level(level_text, only, error)) ||
            !diagnostics(session_of(self), has_level ? &only : nullptr, page, rows, error)) {
            return false;
        }
        json = to_json(rows);
        return true;
    });
}

PyObject* netlist_list_subckts(PyObject* self, PyObject* args, PyObject* kwargs) {
    static const char* keywords[] = {"filter", "sort", "limit", "cursor", nullptr};
    PyObject* filter = Py_None;
    PyObject* sort = nullptr;
    long long limit = 50;
    PyObject* cursor = Py_None;
    bool has_filter = false;
    std::string_view filter_text;
    std::string_view sort_text = "name";
    Page page;
    if (!parse(args, kwargs, "|OULO:list_subckts", keywords, &filter, &sort, &limit, &cursor) ||
        !optional_text(filter, "filter", has_filter, filter_text) ||
        (sort != nullptr && !text_of(sort, "sort", sort_text)) || !page_of(cursor, page)) {
        return nullptr;
    }
    return reply([&](QueryError& error, std::string& json) {
        SubcktSort order;
        Paged<SubcktRow> rows;
        if (!set_limit(limit, page, error) || !read_subckt_sort(sort_text, order, error) ||
            !list_subckts(session_of(self), filter_text, order, page, rows, error)) {
            return false;
        }
        json = to_json(rows);
        return true;
    });
}

PyObject* netlist_subckt_info(PyObject* self, PyObject* args, PyObject* kwargs) {
    static const char* keywords[] = {"name", "limit", "cursor", nullptr};
    PyObject* name = nullptr;
    long long limit = 50;
    PyObject* cursor = Py_None;
    std::string_view name_text;
    Page page;
    if (!parse(args, kwargs, "U|LO:subckt_info", keywords, &name, &limit, &cursor) ||
        !text_of(name, "name", name_text) || !page_of(cursor, page)) {
        return nullptr;
    }
    return reply([&](QueryError& error, std::string& json) {
        SubcktInfo info;
        if (!set_limit(limit, page, error) ||
            !subckt_info(session_of(self), name_text, page, info, error)) {
            return false;
        }
        json = to_json(info);
        return true;
    });
}

PyObject* netlist_subckt_text(PyObject* self, PyObject* args, PyObject* kwargs) {
    static const char* keywords[] = {"name", "limit", "cursor", nullptr};
    PyObject* name = nullptr;
    long long limit = 200;
    PyObject* cursor = Py_None;
    std::string_view name_text;
    Page page;
    if (!parse(args, kwargs, "U|LO:subckt_text", keywords, &name, &limit, &cursor) ||
        !text_of(name, "name", name_text) || !page_of(cursor, page)) {
        return nullptr;
    }
    return reply([&](QueryError& error, std::string& json) {
        SubcktText text;
        if (!set_limit(limit, page, error) ||
            !subckt_text(session_of(self), name_text, page, text, error)) {
            return false;
        }
        json = to_json(text);
        return true;
    });
}

PyObject* netlist_instances_of(PyObject* self, PyObject* args, PyObject* kwargs) {
    static const char* keywords[] = {"name", "limit", "cursor", nullptr};
    PyObject* name = nullptr;
    long long limit = 50;
    PyObject* cursor = Py_None;
    std::string_view name_text;
    Page page;
    if (!parse(args, kwargs, "U|LO:instances_of", keywords, &name, &limit, &cursor) ||
        !text_of(name, "name", name_text) || !page_of(cursor, page)) {
        return nullptr;
    }
    return reply([&](QueryError& error, std::string& json) {
        Paged<InstanceRef> lines;
        if (!set_limit(limit, page, error) ||
            !instances_of(session_of(self), name_text, page, lines, error)) {
            return false;
        }
        json = to_json(lines);
        return true;
    });
}

PyObject* netlist_element_info(PyObject* self, PyObject* args, PyObject* kwargs) {
    static const char* keywords[] = {"path", nullptr};
    PyObject* path = nullptr;
    std::string_view path_text;
    if (!parse(args, kwargs, "U:element_info", keywords, &path) ||
        !text_of(path, "path", path_text)) {
        return nullptr;
    }
    return reply([&](QueryError& error, std::string& json) {
        ElementInfo info;
        if (!element_info(session_of(self), path_text, info, error)) return false;
        json = to_json(info);
        return true;
    });
}

PyObject* netlist_resolve_param(PyObject* self, PyObject* args, PyObject* kwargs) {
    static const char* keywords[] = {"scope_path", "name", nullptr};
    PyObject* scope_path = nullptr;
    PyObject* name = nullptr;
    std::string_view scope_text;
    std::string_view name_text;
    if (!parse(args, kwargs, "UU:resolve_param", keywords, &scope_path, &name) ||
        !text_of(scope_path, "scope_path", scope_text) || !text_of(name, "name", name_text)) {
        return nullptr;
    }
    return reply([&](QueryError& error, std::string& json) {
        Resolved value;
        if (!resolve_param(session_of(self), scope_text, name_text, value, error)) return false;
        json = to_json(value);
        return true;
    });
}

PyObject* netlist_resolve_element(PyObject* self, PyObject* args, PyObject* kwargs) {
    static const char* keywords[] = {"path", nullptr};
    PyObject* path = nullptr;
    std::string_view path_text;
    if (!parse(args, kwargs, "U:resolve_element", keywords, &path) ||
        !text_of(path, "path", path_text)) {
        return nullptr;
    }
    return reply([&](QueryError& error, std::string& json) {
        ElementParams params;
        if (!resolve_element(session_of(self), path_text, params, error)) return false;
        json = to_json(params);
        return true;
    });
}

PyObject* netlist_resolve_model(PyObject* self, PyObject* args, PyObject* kwargs) {
    static const char* keywords[] = {"path", "names", "limit", "cursor", nullptr};
    PyObject* path = nullptr;
    PyObject* names = Py_None;
    long long limit = 50;
    PyObject* cursor = Py_None;
    std::string_view path_text;
    std::vector<std::string> wanted;
    Page page;
    if (!parse(args, kwargs, "U|OLO:resolve_model", keywords, &path, &names, &limit, &cursor) ||
        !text_of(path, "path", path_text) || !texts_of(names, "names", wanted) ||
        !page_of(cursor, page)) {
        return nullptr;
    }
    return reply([&](QueryError& error, std::string& json) {
        ModelParams params;
        if (!set_limit(limit, page, error) ||
            !resolve_model(session_of(self), path_text, wanted, page, params, error)) {
            return false;
        }
        json = to_json(params);
        return true;
    });
}

PyObject* netlist_net_info(PyObject* self, PyObject* args, PyObject* kwargs) {
    static const char* keywords[] = {"scope_path", "net", "view", "limit", "cursor", nullptr};
    PyObject* scope_path = nullptr;
    PyObject* net = nullptr;
    PyObject* view = nullptr;
    long long limit = 50;
    PyObject* cursor = Py_None;
    std::string_view scope_text;
    std::string_view net_text;
    std::string_view view_text = "logical";
    Page page;
    if (!parse(args, kwargs, "UU|ULO:net_info", keywords, &scope_path, &net, &view, &limit,
               &cursor) ||
        !text_of(scope_path, "scope_path", scope_text) || !text_of(net, "net", net_text) ||
        (view != nullptr && !text_of(view, "view", view_text)) || !page_of(cursor, page)) {
        return nullptr;
    }
    return reply([&](QueryError& error, std::string& json) {
        NetView in_view;
        NetInfo info;
        if (!set_limit(limit, page, error) || !read_net_view(view_text, in_view, error) ||
            !net_info(session_of(self), scope_text, net_text, in_view, page, info, error)) {
            return false;
        }
        json = to_json(info);
        return true;
    });
}

PyObject* netlist_trace_net(PyObject* self, PyObject* args, PyObject* kwargs) {
    static const char* keywords[] = {"scope_path", "net",    "direction", "depth",
                                     "limit",      "cursor", nullptr};
    PyObject* scope_path = nullptr;
    PyObject* net = nullptr;
    PyObject* direction = nullptr;
    long long depth = 3;
    long long limit = 50;
    PyObject* cursor = Py_None;
    std::string_view scope_text;
    std::string_view net_text;
    std::string_view direction_text = "down";
    Page page;
    if (!parse(args, kwargs, "UU|ULLO:trace_net", keywords, &scope_path, &net, &direction,
               &depth, &limit, &cursor) ||
        !text_of(scope_path, "scope_path", scope_text) || !text_of(net, "net", net_text) ||
        (direction != nullptr && !text_of(direction, "direction", direction_text)) ||
        !page_of(cursor, page)) {
        return nullptr;
    }
    return reply([&](QueryError& error, std::string& json) {
        if (depth < 0) {
            return bad_argument(error, "depth " + std::to_string(depth) + " is negative");
        }
        // a depth past the range of the engine has no bound
        const auto steps = static_cast<std::uint32_t>(std::min<long long>(depth, UINT32_MAX));
        TraceDir way;
        NetTrace trace;
        if (!set_limit(limit, page, error) || !read_trace_dir(direction_text, way, error) ||
            !trace_net(session_of(self), scope_text, net_text, way, steps, page, trace, error)) {
            return false;
        }
        json = to_json(trace);
        return true;
    });
}

// A method that takes keywords, as the table of methods holds it
PyCFunction with_keywords(PyCFunctionWithKeywords method) {
    return reinterpret_cast<PyCFunction>(reinterpret_cast<void (*)()>(method));
}

constexpr int kKeywords = METH_VARARGS | METH_KEYWORDS;

PyMethodDef netlist_methods[] = {
    {"summary", netlist_summary, METH_NOARGS,
     "summary($self, /)\n--\n\nAn overview: files, definitions, the root, expanded totals, "
     "`parhier`, diagnostic counts, DSPF files."},
    {"diagnostics", with_keywords(netlist_diagnostics), kKeywords,
     "diagnostics($self, /, level=None, limit=50, cursor=None)\n--\n\n"},
    {"list_subckts", with_keywords(netlist_list_subckts), kKeywords,
     "list_subckts($self, /, filter=None, sort='name', limit=50, cursor=None)\n--\n\n"},
    {"subckt_info", with_keywords(netlist_subckt_info), kKeywords,
     "subckt_info($self, /, name, limit=50, cursor=None)\n--\n\n"},
    {"subckt_text", with_keywords(netlist_subckt_text), kKeywords,
     "subckt_text($self, /, name, limit=200, cursor=None)\n--\n\n"},
    {"instances_of", with_keywords(netlist_instances_of), kKeywords,
     "instances_of($self, /, name, limit=50, cursor=None)\n--\n\n"},
    {"element_info", with_keywords(netlist_element_info), kKeywords,
     "element_info($self, /, path)\n--\n\n"},
    {"resolve_param", with_keywords(netlist_resolve_param), kKeywords,
     "resolve_param($self, /, scope_path, name)\n--\n\n"},
    {"resolve_element", with_keywords(netlist_resolve_element), kKeywords,
     "resolve_element($self, /, path)\n--\n\n"},
    {"resolve_model", with_keywords(netlist_resolve_model), kKeywords,
     "resolve_model($self, /, path, names=None, limit=50, cursor=None)\n--\n\n"},
    {"net_info", with_keywords(netlist_net_info), kKeywords,
     "net_info($self, /, scope_path, net, view='logical', limit=50, cursor=None)\n--\n\n"},
    {"trace_net", with_keywords(netlist_trace_net), kKeywords,
     "trace_net($self, /, scope_path, net, direction='down', depth=3, limit=50, "
     "cursor=None)\n--\n\n"},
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

// A `(file, from_section, to_section)` tuple; false with a Python exception
bool lib_override_of(PyObject* item, std::vector<LibOverride>& overrides) {
    if (!PyTuple_Check(item) || PyTuple_Size(item) != 3) {
        PyErr_SetString(PyExc_TypeError,
                        "a lib_override item is a tuple (file, from_section, to_section)");
        return false;
    }
    LibOverride lib;
    std::string_view from;
    std::string_view to;
    if (!path_of(PyTuple_GetItem(item, 0), lib.file) ||
        !text_of(PyTuple_GetItem(item, 1), "from_section", from) ||
        !text_of(PyTuple_GetItem(item, 2), "to_section", to)) {
        return false;
    }
    lib.from = std::string(from);
    lib.to = std::string(to);
    overrides.push_back(std::move(lib));
    return true;
}

// The tuples of the iterable `value` (None: none); false with a Python
// exception
bool lib_overrides_of(PyObject* value, std::vector<LibOverride>& overrides) {
    if (value == Py_None) return true;
    PyObject* items = PyObject_GetIter(value);
    if (items == nullptr) return false;
    bool read = true;
    PyObject* item = nullptr;
    while (read && (item = PyIter_Next(items)) != nullptr) {
        read = lib_override_of(item, overrides);
        Py_DECREF(item);
    }
    Py_DECREF(items);
    return read && PyErr_Occurred() == nullptr;
}

// `auto`, `yes` or `no` in any letter case, between spaces; false with a
// Python exception
bool title_line_of(PyObject* value, TitleLine& title_line) {
    PyObject* stripped = PyObject_CallMethod(value, "strip", nullptr);
    if (stripped == nullptr) return false;
    std::string_view text;
    std::string word;
    if (text_of(stripped, "title_line", text)) {
        for (char c : text) word += c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    }
    Py_DECREF(stripped);
    if (PyErr_Occurred() != nullptr) return false;
    const std::pair<std::string_view, TitleLine> names[] = {
        {"auto", TitleLine::Auto}, {"yes", TitleLine::Yes}, {"no", TitleLine::No}};
    for (const auto& [name, line] : names) {
        if (word == name) {
            title_line = line;
            return true;
        }
    }
    PyErr_Format(PyExc_ValueError, "title_line `%U` is not one of `auto`, `yes`, `no`", value);
    return false;
}

PyObject* module_load(PyObject* module, PyObject* args, PyObject* kwargs) {
    static const char* keywords[] = {"path", "top", "lib_override", "title_line", nullptr};
    PyObject* path = nullptr;
    PyObject* top = Py_None;
    PyObject* overrides = Py_None;
    PyObject* title_line = nullptr;
    LoadOptions options;
    std::string_view top_text;
    if (!parse(args, kwargs, "O|OOU:load", keywords, &path, &top, &overrides, &title_line) ||
        !path_of(path, options.path) || !optional_text(top, "top", options.has_top, top_text) ||
        !lib_overrides_of(overrides, options.lib_overrides) ||
        (title_line != nullptr && !title_line_of(title_line, options.title_line))) {
        return nullptr;
    }
    options.top = std::string(top_text);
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
    {"load", with_keywords(module_load), kKeywords,
     "load(path, top=None, lib_override=None, title_line='auto')\n--\n\n"
     "Loads the deck `path`. `top`: the definition to use as the root of a bare netlist. "
     "`lib_override`: `(file, from_section, to_section)` tuples. `title_line`: `auto`, "
     "`yes` or `no` (how line 1 is read)."},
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
