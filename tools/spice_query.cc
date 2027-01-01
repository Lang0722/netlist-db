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
//     devices         PATH  KIND  LIMIT  CURSOR  [NET,PIN=NET...]
//     element_info    PATH
//     resolve_param   SCOPE_PATH  NAME
//     resolve_element PATH
//     resolve_model   PATH  NAME,NAME...  LIMIT  CURSOR
//     net_info        SCOPE_PATH  NET  VIEW  LIMIT  CURSOR
//     trace_net       SCOPE_PATH  NET  DIRECTION  DEPTH  LIMIT  CURSOR
//     trace_signal    SCOPE_PATH  NET  DIRECTION  TO  DEPTH  REGISTERS  LIMIT  CURSOR
//     net_summary     SCOPE_PATH  NET  LIMIT  CURSOR
//     level_info      PATH  LIMIT  CURSOR
//
// `load` answers `{"ok": true}` or the error of the load; after a failed
// load, every question gets that error.
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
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
#include "query_explore.h"

using namespace spice::query;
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

// The argument `text`, the `name` of a question: digits, and no more than a `T` holds
template <class T>
bool read_number(const char* name, string_view text, T& number, QueryError& error) {
    const char* end = text.data() + text.size();
    const auto [stop, failed] = std::from_chars(text.data(), end, number);
    if (failed == std::errc() && stop == end) return true;
    return bad_argument(error, string(name) + " `" + string(text) + "` is not a number");
}

bool read_page(string_view limit, string_view cursor, Page& page, QueryError& error) {
    page.has_cursor = !cursor.empty();
    page.cursor = string(cursor);
    return read_number("limit", limit, page.limit, error);
}

// Separated by `,`.
std::vector<string> names_of(string_view list) {
    std::vector<string> names;
    while (!list.empty()) {
        const std::size_t comma = std::min(list.find(','), list.size());
        if (comma > 0) names.emplace_back(list.substr(0, comma));
        list.remove_prefix(std::min(comma + 1, list.size()));
    }
    return names;
}

// The JSON of `found` when the query `answered`, else that of its `error`
template <class Answer>
string reply(bool answered, const Answer& found, const QueryError& error) {
    return answered ? to_json(found) : to_json(error);
}

// A query about one name or path, with a page
template <class Answer>
string paged(bool (*ask)(const Session&, string_view, const Page&, Answer&, QueryError&),
             const Session& deck, const std::vector<string_view>& fields) {
    QueryError error;
    Page page;
    Answer found;
    return reply(read_page(fields[2], fields[3], page, error) &&
                     ask(deck, fields[1], page, found, error),
                 found, error);
}

string answer(const Session& deck, string_view line) {
    const std::vector<string_view> f = fields_of(line);
    const string_view query = f[0];
    const std::size_t count = f.size();
    QueryError error;
    Page page;
    if (query == "load" && count == 1) return "{\"ok\":true}";
    if (query == "summary" && count == 1) return to_json(summary(deck));
    if (query == "diagnostics" && count == 4) {
        DiagLevel only = DiagLevel::Error;
        Paged<DiagnosticRow> rows;
        const bool all = f[1].empty();
        return reply(read_page(f[2], f[3], page, error) &&
                         (all || read_level(f[1], only, error)) &&
                         diagnostics(deck, all ? nullptr : &only, page, rows, error),
                     rows, error);
    }
    if (query == "analyses" && count == 3) {
        Analyses lines;
        return reply(read_page(f[1], f[2], page, error) && analyses(deck, page, lines, error),
                     lines, error);
    }
    if (query == "list_subckts" && count == 5) {
        SubcktSort order;
        Paged<SubcktRow> rows;
        return reply(read_page(f[3], f[4], page, error) && read_subckt_sort(f[2], order, error) &&
                         list_subckts(deck, f[1], order, page, rows, error),
                     rows, error);
    }
    if (query == "subckt_info" && count == 4) return paged(subckt_info, deck, f);
    if (query == "subckt_text" && count == 4) return paged(subckt_text, deck, f);
    if (query == "instances_of" && count == 4) return paged(instances_of, deck, f);
    if (query == "devices" && (count == 5 || count == 6)) {
        Devices rows;
        const std::vector<string> nets = names_of(count == 6 ? f[5] : "");
        return reply(read_page(f[3], f[4], page, error) &&
                         devices(deck, f[1], f[2], nets, page, rows, error),
                     rows, error);
    }
    if (query == "element_info" && count == 2) {
        ElementInfo info;
        return reply(element_info(deck, f[1], info, error), info, error);
    }
    if (query == "resolve_param" && count == 3) {
        Resolved value;
        return reply(resolve_param(deck, f[1], f[2], value, error), value, error);
    }
    if (query == "resolve_element" && count == 2) {
        ElementParams params;
        return reply(resolve_element(deck, f[1], params, error), params, error);
    }
    if (query == "resolve_model" && count == 5) {
        ModelParams params;
        return reply(read_page(f[3], f[4], page, error) &&
                         resolve_model(deck, f[1], names_of(f[2]), page, params, error),
                     params, error);
    }
    if (query == "net_info" && count == 6) {
        NetView view;
        NetInfo info;
        return reply(read_page(f[4], f[5], page, error) && read_net_view(f[3], view, error) &&
                         net_info(deck, f[1], f[2], view, page, info, error),
                     info, error);
    }
    if (query == "trace_net" && count == 7) {
        std::uint32_t depth = 0;
        TraceDir way;
        NetTrace trace;
        return reply(read_number("depth", f[4], depth, error) &&
                         read_page(f[5], f[6], page, error) && read_trace_dir(f[3], way, error) &&
                         trace_net(deck, f[1], f[2], way, depth, page, trace, error),
                     trace, error);
    }
    if (query == "trace_signal" && count == 9) {
        SignalTraceOptions options;
        SignalTraceInfo trace;
        options.to = f[4];
        options.has_depth = !f[5].empty();
        return reply((!options.has_depth || read_number("depth", f[5], options.depth, error)) &&
                         read_page(f[7], f[8], page, error) &&
                         read_signal_dir(f[3], options.direction, error) &&
                         read_register_rule(f[6], options.through_registers, error) &&
                         trace_signal(deck, f[1], f[2], options, page, trace, error),
                     trace, error);
    }
    if (query == "net_summary" && count == 5) {
        NetSummary found;
        return reply(read_page(f[3], f[4], page, error) &&
                         net_summary(deck, f[1], f[2], page, found, error),
                     found, error);
    }
    if (query == "level_info" && count == 4) return paged(level_info, deck, f);
    string question(line);
    std::replace(question.begin(), question.end(), '\t', ' ');
    bad_argument(error, "`" + question + "` is not a question");
    return to_json(error);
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
    LoadOptions options;
    options.path = argv[1];
    options.has_top = top != nullptr;
    options.top = top != nullptr ? top : "";
    LoadError why;
    const std::unique_ptr<Session> deck = Session::load(options, why);
    const string failed = deck == nullptr ? to_json(why) : "";

    std::ios::sync_with_stdio(false);
    string out;
    if (explore) {
        for (const string& question :
             query_explore::explore_deck(deck.get(), file_bytes(argv[1]), options.top)) {
            out += question + '\n';
        }
        std::fwrite(out.data(), 1, out.size(), stdout);
        return 0;
    }
    string line;
    while (std::getline(std::cin, line)) {
        out = deck == nullptr ? failed : answer(*deck, line);
        out += '\n';
        std::fwrite(out.data(), 1, out.size(), stdout);
        std::fflush(stdout); // a program can wait for it before it asks on
    }
    return 0;
}
