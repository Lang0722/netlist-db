// The questions that `spice_query --explore` prints for a deck, found by
// asking: every subckt, the elements and nets of the scopes from the top
// down, the parameters, some pages and some names that do not exist.
// `tests/answers.py` asks them and keeps a digest of the answers.
#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "query/element_info.h"
#include "query/session.h"
#include "query/subckts.h"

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
constexpr std::size_t kMaxNets = 30;
constexpr std::size_t kMaxNames = 60;

// The length of a UTF-8 sequence that starts with `lead`, and the range of
// its second byte; 0 for a byte that starts none
inline int utf8_length(unsigned char lead, unsigned char& low, unsigned char& high) {
    low = 0x80;
    high = 0xbf;
    if (lead < 0x80) return 1;
    if (lead >= 0xc2 && lead <= 0xdf) return 2;
    if (lead == 0xe0) low = 0xa0;
    if (lead == 0xed) high = 0x9f;
    if (lead >= 0xe0 && lead <= 0xef) return 3;
    if (lead == 0xf0) low = 0x90;
    if (lead == 0xf4) high = 0x8f;
    if (lead >= 0xf0 && lead <= 0xf4) return 4;
    return 0;
}

// `bytes` as UTF-8, each longest bad part of a sequence replaced by U+FFFD
inline string lossy_utf8(string_view bytes) {
    string out;
    out.reserve(bytes.size());
    std::size_t i = 0;
    while (i < bytes.size()) {
        unsigned char low = 0;
        unsigned char high = 0;
        const int length = utf8_length(static_cast<unsigned char>(bytes[i]), low, high);
        std::size_t good = length > 0 ? 1 : 0;
        while (good > 0 && good < static_cast<std::size_t>(length) && i + good < bytes.size()) {
            const auto next = static_cast<unsigned char>(bytes[i + good]);
            if (next < low || next > high) break;
            low = 0x80;
            high = 0xbf;
            ++good;
        }
        if (length > 0 && good == static_cast<std::size_t>(length)) {
            out.append(bytes.substr(i, good));
        } else {
            out += "\xef\xbf\xbd";
        }
        i += good > 0 ? good : 1;
    }
    return out;
}

// The character of the UTF-8 text `text` that starts at byte `at`
inline char32_t char_at(string_view text, std::size_t at, std::size_t& length) {
    unsigned char low = 0;
    unsigned char high = 0;
    const auto lead = static_cast<unsigned char>(text[at]);
    length = static_cast<std::size_t>(utf8_length(lead, low, high));
    if (length <= 1) {
        length = 1;
        return lead;
    }
    char32_t c = lead & (0x7f >> length);
    for (std::size_t k = 1; k < length; ++k)
        c = (c << 6) | (static_cast<unsigned char>(text[at + k]) & 0x3f);
    return c;
}

// The Unicode White_Space characters
inline bool is_white_space(char32_t c) {
    return (c >= 0x09 && c <= 0x0d) || c == 0x20 || c == 0x85 || c == 0xa0 || c == 0x1680 ||
           (c >= 0x2000 && c <= 0x200a) || c == 0x2028 || c == 0x2029 || c == 0x202f ||
           c == 0x205f || c == 0x3000;
}

inline bool is_ascii_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

inline bool is_name_char(char c) { return is_ascii_alpha(c) || (c >= '0' && c <= '9') || c == '_'; }

inline string ascii_lower(string text) {
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return text;
}

// `items` without repeats (in any ASCII letter case), at most `max` of them,
// in their order
inline std::vector<string> first_distinct(const std::vector<string>& items, std::size_t max) {
    std::unordered_set<string> seen;
    std::vector<string> out;
    for (const string& item : items) {
        if (out.size() == max) break;
        if (seen.insert(ascii_lower(item)).second) out.push_back(item);
    }
    return out;
}

// The first word of each line of `text` that starts with a letter: the names
// of its element lines are among them
inline std::vector<string> first_words(string_view text) {
    std::vector<string> words;
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t end = std::min(text.find('\n', at), text.size());
        std::size_t start = at;
        std::size_t length = 0;
        while (start < end && is_white_space(char_at(text, start, length)))
            start += length;
        std::size_t stop = start;
        while (stop < end && !is_white_space(char_at(text, stop, length)))
            stop += length;
        if (stop > start && is_ascii_alpha(text[start])) {
            words.emplace_back(text.substr(start, stop - start));
        }
        at = end + 1;
    }
    return first_distinct(words, kMaxElements);
}

// The words of `text` that stand before a `=`: the names of its parameters
// are among them
inline std::vector<string> assigned_names(string_view text) {
    std::vector<string> names;
    for (std::size_t at = text.find('='); at != string_view::npos; at = text.find('=', at + 1)) {
        // the text before the `=`, without the white space at its end
        std::size_t end = at;
        while (end > 0) {
            std::size_t start = end - 1;
            while (start > 0 && (static_cast<unsigned char>(text[start]) & 0xc0) == 0x80)
                --start;
            std::size_t length = 0;
            if (!is_white_space(char_at(text, start, length))) break;
            end = start;
        }
        std::size_t start = end;
        while (start > 0 && is_name_char(text[start - 1]))
            --start;
        if (start < end) names.emplace_back(text.substr(start, end - start));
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

// The questions about the elements, parameters and nets of `scope`; the
// scopes of its instances go to `scopes`
inline void explore_scope(Explorer& e, const Scope& scope, string_view text,
                          const std::vector<string>& names, std::vector<Scope>& scopes) {
    using namespace spice::query;
    std::vector<string> params = names;
    std::vector<string> elements;
    if (scope.subckt.empty()) {
        elements = first_words(text);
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
    for (const string& net : first_distinct(nets, kMaxNets)) {
        e.ask_paged({"net_info", scope.path, net, "logical"});
        e.ask_paged({"net_info", scope.path, net, "physical"});
        for (const char* direction : {"down", "up", "both"})
            e.ask_paged({"trace_net", scope.path, net, direction, "3"});
    }
}

// The questions about the deck whose text is `bytes`, loaded as `session`
// (null when the load failed) with the definition `top` as the root (empty:
// the top level)
inline std::vector<string> explore_deck(const spice::query::Session* session, string_view bytes,
                                        const string& top) {
    const string text = lossy_utf8(bytes);
    Explorer e(session);
    e.ask({"load"});
    e.ask({"summary"});
    for (const char* level : {"", "error", "warning", "info"})
        e.ask_paged({"diagnostics", level});
    e.ask({"diagnostics", "", "2", "x"});

    // the subckts
    e.ask_paged({"list_subckts", "", "name"});
    e.ask_paged({"list_subckts", "", "copies"});
    e.ask_paged({"list_subckts", "", "devices"});
    const std::vector<string> subckts = first_distinct(subckt_names(session), kMaxSubckts);
    if (!subckts.empty()) {
        const string& first = subckts.front();
        std::size_t start = 0;
        for (int k = 0; k < 2 && start < first.size(); ++k) {
            std::size_t length = 0;
            char_at(first, start, length);
            start += length;
        }
        const string head = first.substr(0, start);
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
    e.ask({"element_info", ""});
    e.ask({"element_info", "no_such_element"});
    e.ask({"resolve_param", "no_such_scope", "x"});
    e.ask({"resolve_param", "", "no_such_name"});
    e.ask({"net_info", "", "no_such_net", "logical", kAll, ""});
    e.ask({"trace_net", "", "no_such_net", "down", "3", kAll, ""});
    return e.questions();
}

} // namespace query_explore
