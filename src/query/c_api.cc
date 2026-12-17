// The C API of the query engine (spice/query.h): each function asks one query
// and gives the JSON of the answer or of the error. The answers that have moved
// to the layer on the engine come from the session; the others from the old
// query engine (src/query/old), loaded on the first of them. No exception
// leaves it: the engine throws none, and one of the standard library (out of
// memory) becomes the error `internal`.
#include "spice/query.h"

#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>
#include <string_view>
#include <vector>

#include "c_text.h"
#include "query/diagnostics.h"
#include "query/instances_of.h"
#include "query/json.h"
#include "query/old/element_info.h"
#include "query/old/load.h"
#include "query/old/nets/net_info.h"
#include "query/old/nets/trace_net.h"
#include "query/old/params/resolve_element.h"
#include "query/old/params/resolve_model.h"
#include "query/old/params/resolve_param.h"
#include "query/session.h"
#include "query/subckts.h"
#include "query/summary.h"

using namespace spice::query;

struct spice_deck {
    std::unique_ptr<Session> session;
};

namespace {

using spice::view_of;
using OldDatabase = old::Database;

Page page_of(spice_page page) {
    Page asked;
    asked.limit = page.limit;
    asked.has_cursor = page.cursor.text != nullptr;
    asked.cursor = std::string(view_of(page.cursor));
    return asked;
}

// Freed by the caller with `spice_free_text`; null when out of memory
char* text_for_caller(const std::string& json) {
    char* text = static_cast<char*>(std::malloc(json.size() + 1));
    if (text != nullptr) std::memcpy(text, json.c_str(), json.size() + 1);
    return text;
}

// `ask(error, json)` sets the answer's JSON and returns true, or sets `error`.
// Sets `*answer` to the JSON of the answer or the error; true for the answer.
template <class Ask>
bool reply(char** answer, Ask ask) {
    std::string json;
    bool answered = false;
    try {
        QueryError error;
        answered = ask(error, json);
        if (!answered) json = to_json(error);
    } catch (const std::exception& bug) {
        answered = false;
        json = internal_error_json(bug.what());
    }
    *answer = text_for_caller(json);
    return answered;
}

// `reply` for a question that the old query engine answers: `ask(db, error,
// json)`. A failed load of its database is the answer's error.
template <class Ask>
bool reply_old(const spice_deck* deck, char** answer, Ask ask) {
    std::string json;
    bool answered = false;
    try {
        LoadError failed;
        const old::Database* db = deck->session->old_database(failed);
        if (db == nullptr) {
            json = to_json(failed);
        } else {
            QueryError error;
            answered = ask(*db, error, json);
            if (!answered) json = to_json(error);
        }
    } catch (const std::exception& bug) {
        answered = false;
        json = internal_error_json(bug.what());
    }
    *answer = text_for_caller(json);
    return answered;
}

LoadOptions load_options(const spice_load_options& from) {
    LoadOptions options;
    options.path = std::string(view_of(from.path));
    options.has_top = from.top.text != nullptr;
    options.top = std::string(view_of(from.top));
    for (std::size_t k = 0; k < from.lib_override_count; ++k) {
        const spice_lib_override& lib = from.lib_overrides[k];
        options.lib_overrides.push_back({std::string(view_of(lib.file)),
                                         std::string(view_of(lib.from)),
                                         std::string(view_of(lib.to))});
    }
    switch (from.title_line) {
    case SPICE_TITLE_NOT_DOT: options.title_line = spice::TitleLine::NotDot; break;
    case SPICE_TITLE_AUTO: options.title_line = spice::TitleLine::Auto; break;
    case SPICE_TITLE_YES: options.title_line = spice::TitleLine::Yes; break;
    case SPICE_TITLE_NO: options.title_line = spice::TitleLine::No; break;
    }
    options.texts = spice::supply_of(from.supply, from.supply_context);
    return options;
}

} // namespace

extern "C" {

void spice_supplied_bytes(spice_supplied* supplied, spice_str bytes) {
    supplied->text.text = spice::decode_text(std::string(view_of(bytes)));
}

void spice_supplied_error(spice_supplied* supplied, spice_str message) {
    supplied->text.error = std::string(view_of(message));
}

spice_deck* spice_load(const spice_load_options* options, char** error) {
    spice_deck* deck = nullptr;
    std::string failed;
    try {
        deck = new spice_deck;
        LoadError why;
        deck->session = Session::load(load_options(*options), why);
        if (deck->session != nullptr) return deck;
        failed = to_json(why);
    } catch (const std::exception& bug) {
        failed = internal_error_json(bug.what());
    }
    delete deck;
    *error = text_for_caller(failed);
    return nullptr;
}

void spice_free_deck(spice_deck* deck) { delete deck; }

void spice_free_text(char* text) { std::free(text); }

bool spice_summary(const spice_deck* deck, char** answer) {
    return reply(answer, [&](QueryError&, std::string& json) {
        json = to_json(summary(*deck->session));
        return true;
    });
}

bool spice_diagnostics(const spice_deck* deck, spice_str level, spice_page page, char** answer) {
    return reply(answer, [&](QueryError& error, std::string& json) {
        DiagLevel only = DiagLevel::Error;
        const bool all = level.text == nullptr;
        Paged<DiagnosticRow> rows;
        if (!all && !read_level(view_of(level), only, error)) return false;
        if (!diagnostics(*deck->session, all ? nullptr : &only, page_of(page), rows, error)) {
            return false;
        }
        json = to_json(rows);
        return true;
    });
}

bool spice_list_subckts(const spice_deck* deck, spice_str filter, spice_str sort, spice_page page,
                        char** answer) {
    return reply(answer, [&](QueryError& error, std::string& json) {
        SubcktSort order;
        Paged<SubcktRow> rows;
        if (!read_subckt_sort(view_of(sort), order, error) ||
            !list_subckts(*deck->session, view_of(filter), order, page_of(page), rows, error)) {
            return false;
        }
        json = to_json(rows);
        return true;
    });
}

bool spice_subckt_info(const spice_deck* deck, spice_str name, spice_page page, char** answer) {
    return reply(answer, [&](QueryError& error, std::string& json) {
        SubcktInfo info;
        if (!subckt_info(*deck->session, view_of(name), page_of(page), info, error)) return false;
        json = to_json(info);
        return true;
    });
}

bool spice_subckt_text(const spice_deck* deck, spice_str name, spice_page page, char** answer) {
    return reply(answer, [&](QueryError& error, std::string& json) {
        SubcktText text;
        if (!subckt_text(*deck->session, view_of(name), page_of(page), text, error)) return false;
        json = to_json(text);
        return true;
    });
}

bool spice_instances_of(const spice_deck* deck, spice_str name, spice_page page, char** answer) {
    return reply(answer, [&](QueryError& error, std::string& json) {
        Paged<InstanceRef> lines;
        if (!instances_of(*deck->session, view_of(name), page_of(page), lines, error)) return false;
        json = to_json(lines);
        return true;
    });
}

bool spice_element_info(const spice_deck* deck, spice_str path, char** answer) {
    return reply_old(deck, answer,
                     [&](const OldDatabase& db, QueryError& error, std::string& json) {
                         ElementInfo info;
                         if (!old::element_info(db, view_of(path), info, error)) return false;
                         json = to_json(info);
                         return true;
                     });
}

bool spice_resolve_param(const spice_deck* deck, spice_str scope_path, spice_str name,
                         char** answer) {
    return reply_old(
        deck, answer, [&](const OldDatabase& db, QueryError& error, std::string& json) {
            Resolved value;
            if (!old::resolve_param(db, view_of(scope_path), view_of(name), value, error)) {
                return false;
            }
            json = to_json(value);
            return true;
        });
}

bool spice_resolve_element(const spice_deck* deck, spice_str path, char** answer) {
    return reply_old(deck, answer,
                     [&](const OldDatabase& db, QueryError& error, std::string& json) {
                         ElementParams params;
                         if (!old::resolve_element(db, view_of(path), params, error)) return false;
                         json = to_json(params);
                         return true;
                     });
}

bool spice_resolve_model(const spice_deck* deck, spice_str path, const spice_str* names,
                         size_t name_count, spice_page page, char** answer) {
    return reply_old(
        deck, answer, [&](const OldDatabase& db, QueryError& error, std::string& json) {
            std::vector<std::string> wanted;
            for (std::size_t k = 0; k < name_count; ++k) wanted.emplace_back(view_of(names[k]));
            ModelParams params;
            if (!old::resolve_model(db, view_of(path), wanted, page_of(page), params, error)) {
                return false;
            }
            json = to_json(params);
            return true;
        });
}

bool spice_net_info(const spice_deck* deck, spice_str scope_path, spice_str net, spice_str view,
                    spice_page page, char** answer) {
    return reply_old(deck, answer,
                     [&](const OldDatabase& db, QueryError& error, std::string& json) {
                         NetView in_view;
                         NetInfo info;
                         if (!read_net_view(view_of(view), in_view, error) ||
                             !old::net_info(db, view_of(scope_path), view_of(net), in_view,
                                            page_of(page), info, error)) {
                             return false;
                         }
                         json = to_json(info);
                         return true;
                     });
}

bool spice_trace_net(const spice_deck* deck, spice_str scope_path, spice_str net,
                     spice_str direction, uint32_t depth, spice_page page, char** answer) {
    return reply_old(deck, answer,
                     [&](const OldDatabase& db, QueryError& error, std::string& json) {
                         TraceDir way;
                         NetTrace trace;
                         if (!read_trace_dir(view_of(direction), way, error) ||
                             !old::trace_net(db, view_of(scope_path), view_of(net), way, depth,
                                             page_of(page), trace, error)) {
                             return false;
                         }
                         json = to_json(trace);
                         return true;
                     });
}

} // extern "C"
