// spice_query DECK [--top NAME] [--explore] < QUESTIONS
//
// Answers questions about DECK, one a line on stdin, one JSON answer a line
// on stdout, or `{"error": {"kind", "message", "suggestions"}}`.
// `--top NAME`: the definition NAME is the root of the instance paths.
// `--explore`: reads no questions, and prints the questions to ask about
// DECK (query_explore.h).
//
// A question is a query and its arguments, separated by tabs. An empty
// argument is "none" (no filter, no cursor):
//
//     load
//     summary
//     diagnostics     LEVEL  LIMIT  CURSOR
//     analyses        LIMIT  CURSOR
//     list_subckts    FILTER  SORT  LIMIT  CURSOR
//     subckt_info     NAME  LIMIT  CURSOR
//     subckt_text     NAME  LIMIT  CURSOR
//     instances_of    NAME  LIMIT  CURSOR
//     devices         PATH  KIND  LIMIT  CURSOR
//     element_info    PATH
//     resolve_param   SCOPE_PATH  NAME
//     resolve_element PATH
//     resolve_model   PATH  NAME,NAME...  LIMIT  CURSOR
//     net_info        SCOPE_PATH  NET  VIEW  LIMIT  CURSOR
//     trace_net       SCOPE_PATH  NET  DIRECTION  DEPTH  LIMIT  CURSOR
//
// `load` answers `{"ok": true}` or the error of the load; after a failed
// load, every question gets that error. The tool asks through spice/query.h,
// as the bindings do.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/c_deck.h"
#include "query/json.h"
#include "query_explore.h"
#include "spice/query.h"

using spice::query::bad_argument;
using spice::query::QueryError;
using spice::query::to_json;
using std::string;
using std::string_view;

namespace {

std::vector<string_view> fields_of(string_view line) {
    std::vector<string_view> fields;
    for (;;) {
        std::size_t tab = line.find('\t');
        fields.push_back(line.substr(0, tab));
        if (tab == string_view::npos) return fields;
        line.remove_prefix(tab + 1);
    }
}

spice_str arg(string_view field) { return {field.data(), field.size()}; }

// An empty field is left out.
spice_str optional(string_view field) { return field.empty() ? spice_str{} : arg(field); }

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

// Separated by `,`.
std::vector<spice_str> names_of(string_view list) {
    std::vector<spice_str> names;
    while (!list.empty()) {
        const std::size_t comma = std::min(list.find(','), list.size());
        if (comma > 0) names.push_back(arg(list.substr(0, comma)));
        list.remove_prefix(std::min(comma + 1, list.size()));
    }
    return names;
}

// Frees `json`.
string taken(char* json) {
    string text = json == nullptr ? "" : json;
    spice_free_text(json);
    return text;
}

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
    } else if (query == "analyses" && count == 3) {
        if (!read_page(fields[1], fields[2], page, error)) return to_json(error);
        spice_analyses(deck, page, &json);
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
    } else if (query == "devices" && count == 5) {
        if (!read_page(fields[3], fields[4], page, error)) return to_json(error);
        spice_devices(deck, arg(fields[1]), arg(fields[2]), page, &json);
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
        if (!read_depth(fields[4], depth, error) || !read_page(fields[5], fields[6], page, error)) {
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

// The bytes of the file `path`; none when it cannot be read
string file_bytes(const char* path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream bytes;
    bytes << in.rdbuf();
    return bytes.str();
}

} // namespace

int main(int argc, char** argv) {
    const char* top = nullptr;
    bool explore = false;
    bool usage = argc < 2 || argv[1][0] == '-';
    for (int k = 2; k < argc && !usage; ++k) {
        const string_view flag = argv[k];
        if (flag == "--explore") {
            explore = true;
        } else if (flag == "--top" && k + 1 < argc) {
            top = argv[++k];
        } else {
            usage = true;
        }
    }
    if (usage) {
        std::fprintf(stderr, "usage: spice_query DECK [--top NAME] [--explore] < QUESTIONS\n");
        return 2;
    }
    spice_load_options options{};
    options.path = arg(argv[1]);
    options.top = top != nullptr ? arg(top) : spice_str{};
    options.title_line = SPICE_TITLE_AUTO;
    char* load_error = nullptr;
    spice_deck* deck = spice_load(&options, &load_error);
    const string failed = deck == nullptr ? taken(load_error) : "";

    std::ios::sync_with_stdio(false);
    string out;
    if (explore) {
        const spice::query::Session* session = deck == nullptr ? nullptr : deck->session.get();
        for (const string& question :
             query_explore::explore_deck(session, file_bytes(argv[1]), top != nullptr ? top : ""))
            out += question + '\n';
        std::fwrite(out.data(), 1, out.size(), stdout);
        spice_free_deck(deck);
        return 0;
    }
    string line;
    while (std::getline(std::cin, line)) {
        out = deck == nullptr ? failed : answer(deck, line);
        out += '\n';
        std::fwrite(out.data(), 1, out.size(), stdout);
        std::fflush(stdout); // a program can wait for it before it asks on
    }
    spice_free_deck(deck);
    return 0;
}
