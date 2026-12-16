// The C header over the query engine (spice/query.h): each function
// turns its arguments into those of the query, asks it, and gives the
// JSON of the answer or of the error.
//
// No C++ exception leaves a function of the header: the engine throws
// none itself, and one of the standard library (no memory left) becomes
// the error `internal`.
#include "spice/query.h"

#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>
#include <string_view>
#include <vector>

#include "query/element_info.h"
#include "query/json.h"
#include "query/load.h"
#include "query/nets/net_info.h"
#include "query/nets/trace_net.h"
#include "query/overview.h"
#include "query/params/resolve_element.h"
#include "query/params/resolve_model.h"
#include "query/params/resolve_param.h"
#include "query/subckts.h"

using namespace spice::query;

struct spice_deck {
    Database db;
};

struct spice_supplied {
    spice::SuppliedText text;
};

namespace {

std::string_view view_of(spice_str text) {
    return text.size == 0 ? std::string_view() : std::string_view(text.text, text.size);
}

spice_str str_of(std::string_view text) { return {text.data(), text.size()}; }

Page page_of(spice_page page) {
    Page asked;
    asked.limit = page.limit;
    asked.has_cursor = page.cursor.text != nullptr;
    asked.cursor = std::string(view_of(page.cursor));
    return asked;
}

// A copy of `json` for the caller, who frees it with `spice_free_text`;
// null when there is no memory for it
char* text_for_caller(const std::string& json) {
    char* text = static_cast<char*>(std::malloc(json.size() + 1));
    if (text != nullptr) std::memcpy(text, json.c_str(), json.size() + 1);
    return text;
}

// Asks one query: `ask(error, json)` sets the JSON of its answer and
// returns true, or sets `error`. Sets `*answer` to the JSON of the answer
// or of the error, and returns whether it is the answer.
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
    if (from.supply != nullptr) {
        options.texts = [supply = from.supply, context = from.supply_context](
                            const std::string& path, spice::SuppliedText& supplied) {
            spice_supplied given;
            if (!supply(context, str_of(path), &given)) return false;
            supplied = std::move(given.text);
            return true;
        };
    }
    return options;
}

} // namespace

extern "C" {

void spice_supplied_text(spice_supplied* supplied, spice_str text, uint32_t first_non_utf8,
                         const uint32_t* lone_cr, size_t lone_cr_count) {
    supplied->text.text.text = std::string(view_of(text));
    supplied->text.text.first_non_utf8 = first_non_utf8;
    supplied->text.text.lone_cr.assign(lone_cr, lone_cr + lone_cr_count);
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
        if (load(load_options(*options), deck->db, why)) return deck;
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
        json = to_json(summary(deck->db));
        return true;
    });
}

bool spice_diagnostics(const spice_deck* deck, spice_str level, spice_page page, char** answer) {
    return reply(answer, [&](QueryError& error, std::string& json) {
        LevelFilter filter;
        Paged<DiagnosticRow> rows;
        if (level.text != nullptr && !read_level(view_of(level), filter, error)) return false;
        if (!diagnostics(deck->db, filter, page_of(page), rows, error)) return false;
        json = to_json(rows);
        return true;
    });
}

bool spice_list_subckts(const spice_deck* deck, spice_str filter, spice_str sort,
                        spice_page page, char** answer) {
    return reply(answer, [&](QueryError& error, std::string& json) {
        SubcktSort order;
        Paged<SubcktRow> rows;
        if (!read_subckt_sort(view_of(sort), order, error) ||
            !list_subckts(deck->db, view_of(filter), order, page_of(page), rows, error)) {
            return false;
        }
        json = to_json(rows);
        return true;
    });
}

bool spice_subckt_info(const spice_deck* deck, spice_str name, spice_page page, char** answer) {
    return reply(answer, [&](QueryError& error, std::string& json) {
        SubcktInfo info;
        if (!subckt_info(deck->db, view_of(name), page_of(page), info, error)) return false;
        json = to_json(info);
        return true;
    });
}

bool spice_subckt_text(const spice_deck* deck, spice_str name, spice_page page, char** answer) {
    return reply(answer, [&](QueryError& error, std::string& json) {
        SubcktText text;
        if (!subckt_text(deck->db, view_of(name), page_of(page), text, error)) return false;
        json = to_json(text);
        return true;
    });
}

bool spice_instances_of(const spice_deck* deck, spice_str name, spice_page page, char** answer) {
    return reply(answer, [&](QueryError& error, std::string& json) {
        Paged<InstanceRef> lines;
        if (!instances_of(deck->db, view_of(name), page_of(page), lines, error)) return false;
        json = to_json(lines);
        return true;
    });
}

bool spice_element_info(const spice_deck* deck, spice_str path, char** answer) {
    return reply(answer, [&](QueryError& error, std::string& json) {
        ElementInfo info;
        if (!element_info(deck->db, view_of(path), info, error)) return false;
        json = to_json(info);
        return true;
    });
}

bool spice_resolve_param(const spice_deck* deck, spice_str scope_path, spice_str name,
                         char** answer) {
    return reply(answer, [&](QueryError& error, std::string& json) {
        Resolved value;
        if (!resolve_param(deck->db, view_of(scope_path), view_of(name), value, error)) {
            return false;
        }
        json = to_json(value);
        return true;
    });
}

bool spice_resolve_element(const spice_deck* deck, spice_str path, char** answer) {
    return reply(answer, [&](QueryError& error, std::string& json) {
        ElementParams params;
        if (!resolve_element(deck->db, view_of(path), params, error)) return false;
        json = to_json(params);
        return true;
    });
}

bool spice_resolve_model(const spice_deck* deck, spice_str path, const spice_str* names,
                         size_t name_count, spice_page page, char** answer) {
    return reply(answer, [&](QueryError& error, std::string& json) {
        std::vector<std::string> wanted;
        for (std::size_t k = 0; k < name_count; ++k) wanted.emplace_back(view_of(names[k]));
        ModelParams params;
        if (!resolve_model(deck->db, view_of(path), wanted, page_of(page), params, error)) {
            return false;
        }
        json = to_json(params);
        return true;
    });
}

bool spice_net_info(const spice_deck* deck, spice_str scope_path, spice_str net, spice_str view,
                    spice_page page, char** answer) {
    return reply(answer, [&](QueryError& error, std::string& json) {
        NetView in_view;
        NetInfo info;
        if (!read_net_view(view_of(view), in_view, error) ||
            !net_info(deck->db, view_of(scope_path), view_of(net), in_view, page_of(page), info,
                      error)) {
            return false;
        }
        json = to_json(info);
        return true;
    });
}

bool spice_trace_net(const spice_deck* deck, spice_str scope_path, spice_str net,
                     spice_str direction, uint32_t depth, spice_page page, char** answer) {
    return reply(answer, [&](QueryError& error, std::string& json) {
        TraceDir way;
        NetTrace trace;
        if (!read_trace_dir(view_of(direction), way, error) ||
            !trace_net(deck->db, view_of(scope_path), view_of(net), way, depth, page_of(page),
                       trace, error)) {
            return false;
        }
        json = to_json(trace);
        return true;
    });
}

} // extern "C"
