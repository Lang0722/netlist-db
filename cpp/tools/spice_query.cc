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
// The tool asks through the C header of the engine (spice/query.h), as
// the bindings do. The Rust tool `query/examples/ask.rs` reads the same
// questions: `tests/answers.py` asks both and compares the answers.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/json.h"
#include "spice/query.h"

using spice::query::bad_argument;
using spice::query::QueryError;
using spice::query::to_json;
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

// The field `field` as an argument
spice_str arg(string_view field) { return {field.data(), field.size()}; }

// The field `field` as an argument that an empty field leaves out
spice_str optional(string_view field) { return field.empty() ? spice_str{} : arg(field); }

// Sets `page` to the page that the fields `limit` and `cursor` ask for.
bool read_page(string_view limit, string_view cursor, spice_page& page, QueryError& error) {
    page.limit = 0;
    if (limit.empty()) return bad_argument(error, "limit `` is not a number");
    for (char c : limit) {
        if (c < '0' || c > '9') {
            return bad_argument(error, "limit `" + string(limit) + "` is not a number");
        }
        page.limit = page.limit * 10 + static_cast<std::size_t>(c - '0');
    }
    page.cursor = optional(cursor);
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
std::vector<spice_str> names_of(string_view list) {
    std::vector<spice_str> names;
    while (!list.empty()) {
        const std::size_t comma = std::min(list.find(','), list.size());
        if (comma > 0) names.push_back(arg(list.substr(0, comma)));
        list.remove_prefix(std::min(comma + 1, list.size()));
    }
    return names;
}

// The text `json` that the engine gave, which is freed
string taken(char* json) {
    string text = json == nullptr ? "" : json;
    spice_free_text(json);
    return text;
}

// The answer to the question `line` about `deck`, as JSON
string answer(const spice_deck* deck, string_view line) {
    const std::vector<string_view> fields = fields_of(line);
    const string_view query = fields[0];
    const std::size_t count = fields.size();
    QueryError error;
    spice_page page{};
    char* json = nullptr;
    if (query == "load" && count == 1) return "{\"ok\":true}";
    if (query == "summary" && count == 1) {
        spice_summary(deck, &json);
    } else if (query == "diagnostics" && count == 4) {
        if (!read_page(fields[2], fields[3], page, error)) return to_json(error);
        spice_diagnostics(deck, optional(fields[1]), page, &json);
    } else if (query == "list_subckts" && count == 5) {
        if (!read_page(fields[3], fields[4], page, error)) return to_json(error);
        spice_list_subckts(deck, arg(fields[1]), arg(fields[2]), page, &json);
    } else if (query == "subckt_info" && count == 4) {
        if (!read_page(fields[2], fields[3], page, error)) return to_json(error);
        spice_subckt_info(deck, arg(fields[1]), page, &json);
    } else if (query == "subckt_text" && count == 4) {
        if (!read_page(fields[2], fields[3], page, error)) return to_json(error);
        spice_subckt_text(deck, arg(fields[1]), page, &json);
    } else if (query == "instances_of" && count == 4) {
        if (!read_page(fields[2], fields[3], page, error)) return to_json(error);
        spice_instances_of(deck, arg(fields[1]), page, &json);
    } else if (query == "element_info" && count == 2) {
        spice_element_info(deck, arg(fields[1]), &json);
    } else if (query == "resolve_param" && count == 3) {
        spice_resolve_param(deck, arg(fields[1]), arg(fields[2]), &json);
    } else if (query == "resolve_element" && count == 2) {
        spice_resolve_element(deck, arg(fields[1]), &json);
    } else if (query == "resolve_model" && count == 5) {
        if (!read_page(fields[3], fields[4], page, error)) return to_json(error);
        const std::vector<spice_str> names = names_of(fields[2]);
        spice_resolve_model(deck, arg(fields[1]), names.data(), names.size(), page, &json);
    } else if (query == "net_info" && count == 6) {
        if (!read_page(fields[4], fields[5], page, error)) return to_json(error);
        spice_net_info(deck, arg(fields[1]), arg(fields[2]), arg(fields[3]), page, &json);
    } else if (query == "trace_net" && count == 7) {
        std::uint32_t depth = 0;
        if (!read_depth(fields[4], depth, error) ||
            !read_page(fields[5], fields[6], page, error)) {
            return to_json(error);
        }
        spice_trace_net(deck, arg(fields[1]), arg(fields[2]), arg(fields[3]), depth, page, &json);
    } else {
        string question(line);
        std::replace(question.begin(), question.end(), '\t', ' ');
        bad_argument(error, "`" + question + "` is not a question");
        return to_json(error);
    }
    return taken(json);
}

} // namespace

int main(int argc, char** argv) {
    const bool with_top = argc == 4 && string_view(argv[2]) == "--top";
    if (argc != 2 && !with_top) {
        std::fprintf(stderr, "usage: spice_query DECK [--top NAME] < QUESTIONS\n");
        return 2;
    }
    spice_load_options options{};
    options.path = arg(argv[1]);
    options.top = with_top ? arg(argv[3]) : spice_str{};
    options.title_line = SPICE_TITLE_AUTO;
    char* load_error = nullptr;
    spice_deck* deck = spice_load(&options, &load_error);
    const string failed = deck == nullptr ? taken(load_error) : "";

    std::ios::sync_with_stdio(false);
    string line;
    string out;
    while (std::getline(std::cin, line)) {
        out = deck == nullptr ? failed : answer(deck, line);
        out += '\n';
        std::fwrite(out.data(), 1, out.size(), stdout);
    }
    spice_free_deck(deck);
    return 0;
}
