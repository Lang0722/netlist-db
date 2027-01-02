// The questions that `spice_query --explore` prints for a deck, found by
// asking: every subckt, the elements and nets of the scopes from the top
// down, the parameters, some pages and some names that do not exist.
// `tests/expected.py` asks them and keeps a digest of the answers.
#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "query/element_info.h"
#include "query/session.h"
#include "query/subckts.h"
#include "spice/circuit.h"
#include "text/chars.h"

namespace query_explore {

using std::string;
using std::string_view;

// A limit that gives every item of a list in one page
constexpr const char* kAll = "1000000";
constexpr std::size_t kAllItems = 1000000;

// How much of a deck the exploration asks about: a large deck gets these
// many questions of each kind, not one for each of its lines
constexpr std::size_t kMaxSubckts = 60;
constexpr std::size_t kMaxScopes = 40;
constexpr std::size_t kMaxDepth = 4;
constexpr std::size_t kMaxElements = 40;
constexpr std::size_t kMaxRootCalls = 5;
constexpr std::size_t kMaxNets = 30;
constexpr std::size_t kMaxNames = 60;

// `items` without repeats (in any ASCII letter case), at most `max` of them,
// in their order
inline std::vector<string> first_distinct(const std::vector<string>& items, std::size_t max) {
    std::unordered_set<string> seen;
    std::vector<string> out;
    for (const string& item : items) {
        if (out.size() == max) break;
        if (seen.insert(spice::ascii_lower(item)).second) out.push_back(item);
    }
    return out;
}

// The first word of each line of `text` that starts with a letter: the names
// of its element lines are among them
inline std::vector<string> first_words(string_view text) {
    std::vector<string> words;
    while (!text.empty()) {
        const std::size_t end = std::min(text.find('\n'), text.size() - 1) + 1;
        const string_view line = spice::trim_spaces_start(text.substr(0, end));
        const string_view word = line.substr(0, line.find_first_of(" \t\r\n"));
        if (!word.empty() && spice::is_ascii_letter(word[0])) words.emplace_back(word);
        text.remove_prefix(end);
    }
    return first_distinct(words, kMaxElements);
}

// The words of `text` that stand before a `=`: the names of its parameters
// are among them
inline std::vector<string> assigned_names(string_view text) {
    auto is_name_char = [](char c) {
        return spice::is_ascii_letter(c) || spice::is_ascii_digit(c) || c == '_';
    };
    std::vector<string> names;
    for (std::size_t at = text.find('='); at != string_view::npos; at = text.find('=', at + 1)) {
        const std::size_t end = text.find_last_not_of(" \t\r\n", at - 1) + 1;
        std::size_t start = end;
        while (start > 0 && is_name_char(text[start - 1])) --start;
        if (at > 0 && start < end) names.emplace_back(text.substr(start, end - start));
    }
    return first_distinct(names, kMaxNames);
}

// The questions of one deck, in the order they are asked, each once
class Explorer {
  public:
    // `session`: null when the load failed
    explicit Explorer(const spice::query::Session* session) : session_(session) {}

    void ask(const std::vector<string>& fields) {
        string question;
        for (std::size_t k = 0; k < fields.size(); ++k) {
            if (k > 0) question += '\t';
            question += fields[k];
        }
        if (asked_.insert(question).second) questions_.push_back(question);
    }

    // A query with a page: all its items, then its first two items and the
    // page after them. `fields` ends before the limit.
    void ask_paged(std::vector<string> fields) {
        fields.push_back(kAll);
        fields.push_back("");
        ask(fields);
        fields[fields.size() - 2] = "2";
        ask(fields);
        fields.back() = "2";
        ask(fields);
    }

    const std::vector<string>& questions() const { return questions_; }
    const spice::query::Session* session() const { return session_; }

  private:
    const spice::query::Session* session_;
    std::vector<string> questions_;
    std::unordered_set<string> asked_;
};

inline spice::query::Page all_items() {
    spice::query::Page page;
    page.limit = kAllItems;
    return page;
}

// A scope to explore: an instance path, and the subckt of that instance
// (empty for the top level). The first scope is the root: the top level, or
// the definition `top` of the load.
struct Scope {
    string path;
    string subckt;
    std::size_t depth = 0;
};

// The names of the subckts, by name
inline std::vector<string> subckt_names(const spice::query::Session* session) {
    std::vector<string> names;
    spice::query::Paged<spice::query::SubcktRow> rows;
    spice::query::QueryError error;
    if (session != nullptr &&
        spice::query::list_subckts(*session, "", spice::query::SubcktSort::Name, all_items(), rows,
                                   error)) {
        for (const spice::query::SubcktRow& row : rows.items)
            names.push_back(row.name);
    }
    return names;
}

// The questions that follow the connections of the nets `nets` of `scope`
inline void explore_signals(Explorer& e, const Scope& scope, const std::vector<string>& nets) {
    for (const string& net : nets) {
        for (const char* direction : {"back", "forward"})
            e.ask({"trace_signal", scope.path, net, direction, "", "", "", kAll, ""});
        e.ask({"net_summary", scope.path, net, kAll, ""});
        e.ask({"devices", scope.path, "", kAll, "", net});
    }
    if (nets.size() < 2) return;
    const string &first = nets.front(), &last = nets.back();
    e.ask_paged({"trace_signal", scope.path, first, "back", "", "3", "through"});
    e.ask_paged({"trace_signal", scope.path, first, "back", last, "", ""});
    e.ask_paged({"net_summary", scope.path, first});
    e.ask({"devices", scope.path, "mosfet", kAll, "", "g=" + first + "," + last});
}

// The questions about the elements, parameters and nets of `scope`; the
// scopes of its instances go to `scopes`
inline void explore_scope(Explorer& e, const Scope& scope, string_view text,
                          const std::vector<string>& names, std::vector<Scope>& scopes) {
    using namespace spice::query;
    std::vector<string> params = names;
    std::vector<string> elements;
    if (scope.subckt.empty()) {
        elements = first_words(text);
        if (e.session() != nullptr) { // (the words of the text can all be those of its subckts)
            const spice::Circuit& circuit = e.session()->circuit();
            const std::vector<spice::Call>& calls = circuit.cells[circuit.root_cell].calls;
            for (std::size_t k = 0; k < std::min(calls.size(), kMaxRootCalls); ++k)
                elements.emplace_back(calls[k].name());
            elements = first_distinct(elements, elements.size());
        }
    } else {
        e.ask({"subckt_info", scope.subckt, kAll, ""});
        SubcktInfo info;
        QueryError error;
        if (e.session() != nullptr &&
            subckt_info(*e.session(), scope.subckt, all_items(), info, error)) {
            for (const NameText& p : info.params)
                params.push_back(p.name);
            for (const NameText& p : info.defaults)
                params.push_back(p.name);
            for (const ElementBrief& b : info.elements.items)
                elements.push_back(b.name);
        }
        elements = first_distinct(elements, kMaxElements);
    }
    std::vector<string> nets;
    for (const string& element : elements) {
        const string path = scope.path.empty() ? element : scope.path + "." + element;
        e.ask({"element_info", path});
        e.ask({"resolve_element", path});
        e.ask_paged({"resolve_model", path, ""});
        ElementInfo info;
        QueryError error;
        if (e.session() == nullptr || !element_info(*e.session(), path, info, error)) continue;
        for (const PinNet& pin : info.pins)
            nets.push_back(pin.net);
        if (!info.binds_to.empty() && scope.depth < kMaxDepth) {
            scopes.push_back(Scope{path, info.binds_to, scope.depth + 1});
        }
    }
    for (const string& name : first_distinct(params, kMaxNames))
        e.ask({"resolve_param", scope.path, name});
    nets = first_distinct(nets, kMaxNets);
    for (const string& net : nets) {
        e.ask_paged({"net_info", scope.path, net, "logical"});
        e.ask_paged({"net_info", scope.path, net, "physical"});
        for (const char* direction : {"down", "up", "both"})
            e.ask_paged({"trace_net", scope.path, net, direction, "3"});
    }
    e.ask_paged({"level_info", scope.path});
    explore_signals(e, scope, nets);
}

// The questions about the deck whose file holds `text`, loaded as `session`
// (null when the load failed) with the definition `top` as the root (empty:
// the top level)
inline std::vector<string> explore_deck(const spice::query::Session* session, string_view text,
                                        const string& top) {
    Explorer e(session);
    e.ask({"load"});
    e.ask({"summary"});
    for (const char* level : {"", "error", "warning", "info"})
        e.ask_paged({"diagnostics", level});
    e.ask({"diagnostics", "", "2", "x"});
    e.ask_paged({"analyses"});
    e.ask_paged({"devices", "", ""});
    for (const char* kind : {"mosfet", "instance", "e"})
        e.ask({"devices", "", kind, kAll, ""});

    // the subckts
    e.ask_paged({"list_subckts", "", "name"});
    e.ask_paged({"list_subckts", "", "copies"});
    e.ask_paged({"list_subckts", "", "devices"});
    const std::vector<string> subckts = first_distinct(subckt_names(session), kMaxSubckts);
    if (!subckts.empty()) {
        const string& first = subckts.front();
        const string head = first.substr(0, 2);
        e.ask({"list_subckts", head, "name", kAll, ""});
        e.ask({"list_subckts", head + "*", "name", kAll, ""});
        e.ask({"subckt_info", first + "_no", kAll, ""});
    }
    for (const string& name : subckts) {
        e.ask_paged({"subckt_info", name});
        e.ask_paged({"subckt_text", name});
        e.ask_paged({"instances_of", name});
    }

    // the scopes, from the top down
    const std::vector<string> names = assigned_names(text);
    std::vector<Scope> scopes{Scope{"", top, 0}};
    for (std::size_t next = 0; next < scopes.size() && next < kMaxScopes; ++next) {
        const Scope scope = scopes[next];
        explore_scope(e, scope, text, names, scopes);
    }

    // what does not exist
    e.ask({"devices", "no_such_scope", "", kAll, ""});
    e.ask({"devices", "", "no_such_kind", kAll, ""});
    e.ask({"element_info", ""});
    e.ask({"element_info", "no_such_element"});
    e.ask({"resolve_param", "no_such_scope", "x"});
    e.ask({"resolve_param", "", "no_such_name"});
    e.ask({"net_info", "", "no_such_net", "logical", kAll, ""});
    e.ask({"trace_net", "", "no_such_net", "down", "3", kAll, ""});
    e.ask({"trace_signal", "", "no_such_net", "back", "", "", "", kAll, ""});
    e.ask({"net_summary", "", "no_such_net", kAll, ""});
    e.ask({"level_info", "no_such_scope", kAll, ""});
    e.ask({"devices", "", "", kAll, "", "no_such_net"});
    return e.questions();
}

} // namespace query_explore
