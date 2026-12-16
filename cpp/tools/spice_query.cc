// spice_query DECK [--top NAME] < QUESTIONS
//
// Answers questions about the deck DECK, one question a line on stdin,
// one answer a line on stdout, as JSON: the answer of the query, or
// `{"error": {"kind", "message", "suggestions"}}` when it fails. `--top
// NAME` loads the deck with the definition NAME as the root of the
// instance paths (`LoadOptions::top`).
//
// A question is the name of a query and its arguments, with a tab between
// them. An empty argument is "none" (no filter, no cursor):
//
//     load
//     summary
//     diagnostics     LEVEL  LIMIT  CURSOR
//     list_subckts    FILTER  SORT  LIMIT  CURSOR
//     subckt_info     NAME  LIMIT  CURSOR
//     subckt_text     NAME  LIMIT  CURSOR
//     instances_of    NAME  LIMIT  CURSOR
//     element_info    PATH
//     resolve_param   SCOPE_PATH  NAME
//     resolve_element PATH
//     resolve_model   PATH  NAME,NAME...  LIMIT  CURSOR
//     net_info        SCOPE_PATH  NET  VIEW  LIMIT  CURSOR
//     trace_net       SCOPE_PATH  NET  DIRECTION  DEPTH  LIMIT  CURSOR
//
// `load` answers `{"ok": true}`, or the error of the load; after a load
// that failed, every question gets that error.
//
// This is the tool of the Rust engine, `query/examples/ask.rs`, with the
// queries that the C++ engine has so far: `tests/answers.py` asks both
// the same questions and compares the answers.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <iostream>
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
using std::string;
using std::string_view;

namespace {

// The fields of `line`, which tabs separate
std::vector<string_view> fields_of(string_view line) {
    std::vector<string_view> fields;
    for (;;) {
        std::size_t tab = line.find('\t');
        fields.push_back(line.substr(0, tab));
        if (tab == string_view::npos) return fields;
        line.remove_prefix(tab + 1);
    }
}

// Sets `page` to the page that the fields `limit` and `cursor` ask for.
bool read_page(string_view limit, string_view cursor, Page& page, QueryError& error) {
    page.limit = 0;
    if (limit.empty()) return bad_argument(error, "limit `` is not a number");
    for (char c : limit) {
        if (c < '0' || c > '9') {
            return bad_argument(error, "limit `" + string(limit) + "` is not a number");
        }
        page.limit = page.limit * 10 + static_cast<std::size_t>(c - '0');
    }
    page.has_cursor = !cursor.empty();
    page.cursor = string(cursor);
    return true;
}

// Sets `depth` to the number of steps that the field `text` asks for.
bool read_depth(string_view text, std::uint32_t& depth, QueryError& error) {
    std::uint64_t value = 0;
    bool is_number = !text.empty();
    for (char c : text) {
        is_number = is_number && c >= '0' && c <= '9' && value <= UINT32_MAX;
        if (is_number) value = value * 10 + static_cast<std::uint64_t>(c - '0');
    }
    if (!is_number || value > UINT32_MAX) {
        return bad_argument(error, "depth `" + string(text) + "` is not a number");
    }
    depth = static_cast<std::uint32_t>(value);
    return true;
}

// The names of `list`, which has a `,` between them
std::vector<string> names_of(string_view list) {
    std::vector<string> names;
    while (!list.empty()) {
        const std::size_t comma = std::min(list.find(','), list.size());
        if (comma > 0) names.emplace_back(list.substr(0, comma));
        list.remove_prefix(std::min(comma + 1, list.size()));
    }
    return names;
}

// The answer to the question `line` about `db`, as JSON
string answer(const Database& db, string_view line) {
    std::vector<string_view> fields = fields_of(line);
    string_view query = fields[0];
    QueryError error;
    Page page;
    if (query == "load" && fields.size() == 1) return "{\"ok\":true}";
    if (query == "summary" && fields.size() == 1) return to_json(summary(db));
    if (query == "diagnostics" && fields.size() == 4) {
        LevelFilter filter;
        Paged<DiagnosticRow> items;
        if ((fields[1].empty() || read_level(fields[1], filter, error)) &&
            read_page(fields[2], fields[3], page, error) &&
            diagnostics(db, filter, page, items, error)) {
            return to_json(items);
        }
        return to_json(error);
    }
    if (query == "list_subckts" && fields.size() == 5) {
        SubcktSort sort;
        Paged<SubcktRow> rows;
        if (read_subckt_sort(fields[2], sort, error) &&
            read_page(fields[3], fields[4], page, error) &&
            list_subckts(db, fields[1], sort, page, rows, error)) {
            return to_json(rows);
        }
        return to_json(error);
    }
    if (query == "instances_of" && fields.size() == 4) {
        Paged<InstanceRef> lines;
        if (read_page(fields[2], fields[3], page, error) &&
            instances_of(db, fields[1], page, lines, error)) {
            return to_json(lines);
        }
        return to_json(error);
    }
    if (query == "subckt_info" && fields.size() == 4) {
        SubcktInfo info;
        if (read_page(fields[2], fields[3], page, error) &&
            subckt_info(db, fields[1], page, info, error)) {
            return to_json(info);
        }
        return to_json(error);
    }
    if (query == "subckt_text" && fields.size() == 4) {
        SubcktText text;
        if (read_page(fields[2], fields[3], page, error) &&
            subckt_text(db, fields[1], page, text, error)) {
            return to_json(text);
        }
        return to_json(error);
    }
    if (query == "element_info" && fields.size() == 2) {
        ElementInfo info;
        return element_info(db, fields[1], info, error) ? to_json(info) : to_json(error);
    }
    if (query == "resolve_param" && fields.size() == 3) {
        Resolved value;
        return resolve_param(db, fields[1], fields[2], value, error) ? to_json(value)
                                                                     : to_json(error);
    }
    if (query == "resolve_element" && fields.size() == 2) {
        ElementParams params;
        return resolve_element(db, fields[1], params, error) ? to_json(params) : to_json(error);
    }
    if (query == "resolve_model" && fields.size() == 5) {
        ModelParams params;
        if (read_page(fields[3], fields[4], page, error) &&
            resolve_model(db, fields[1], names_of(fields[2]), page, params, error)) {
            return to_json(params);
        }
        return to_json(error);
    }
    if (query == "net_info" && fields.size() == 6) {
        NetView view;
        NetInfo info;
        if (read_net_view(fields[3], view, error) &&
            read_page(fields[4], fields[5], page, error) &&
            net_info(db, fields[1], fields[2], view, page, info, error)) {
            return to_json(info);
        }
        return to_json(error);
    }
    if (query == "trace_net" && fields.size() == 7) {
        std::uint32_t depth = 0;
        TraceDir direction;
        NetTrace trace;
        if (read_depth(fields[4], depth, error) && read_trace_dir(fields[3], direction, error) &&
            read_page(fields[5], fields[6], page, error) &&
            trace_net(db, fields[1], fields[2], direction, depth, page, trace, error)) {
            return to_json(trace);
        }
        return to_json(error);
    }
    string question(line);
    for (char& c : question) {
        if (c == '\t') c = ' ';
    }
    bad_argument(error, "`" + question + "` is not a question");
    return to_json(error);
}

} // namespace

int main(int argc, char** argv) {
    const bool with_top = argc == 4 && string_view(argv[2]) == "--top";
    if (argc != 2 && !with_top) {
        std::fprintf(stderr, "usage: spice_query DECK [--top NAME] < QUESTIONS\n");
        return 2;
    }
    LoadOptions options;
    options.path = argv[1];
    if (with_top) {
        options.has_top = true;
        options.top = argv[3];
    }
    Database db;
    LoadError load_error;
    bool loaded = load(options, db, load_error);

    std::ios::sync_with_stdio(false);
    string line;
    string out;
    while (std::getline(std::cin, line)) {
        out = loaded ? answer(db, line) : to_json(load_error);
        out += '\n';
        std::fwrite(out.data(), 1, out.size(), stdout);
    }
    return 0;
}
