#include "scan/separators.h"

#include "scan/lines.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// A quick test, true whenever `read_continuation` can match at `s`: after
// the spaces comes a `+` or a comment, or a line break and then a line
// that starts with `+`, a comment, or is blank. (Most statements end with
// a line break and the next statement: this avoids the scan of it.)
bool may_continue(string_view s) {
    s = trim_spaces_start(s);
    if (starts_with_any(s, "+*$")) return true;
    if (!starts_with(s, '\n')) return false;
    return starts_with_any(trim_spaces_start(s.substr(1)), "+*$\n");
}

// What a separator can hold besides white space and `,`
struct SeparatorRules {
    bool parens;    // `(` and `)` too
    bool lone_plus; // a `+` with no word right after it is a word, not a `+` line
};

bool read_separator(Cursor& c, SeparatorRules rules) {
    Cursor at = c;
    for (;;) {
        char first = at.peek();
        if (at.at_end()) break;
        if (is_space(first)) {
            at.skip(spaces_len(at.rest));
        } else if (first == ',' || (rules.parens && (first == '(' || first == ')'))) {
            at.skip(1);
        } else if (first == '\n' || first == '$' || first == '*' || first == '+') {
            if (first == '+' && rules.lone_plus) {
                char after = at.peek(1);
                bool lone = at.rest.size() == 1 || is_space(after) || after == '\n' ||
                            after == '(' || after == ')' || after == ',';
                if (lone) break;
            }
            // (a `+` line can only start with one of these)
            if (!read_continuation(at)) break;
        } else {
            break;
        }
    }
    if (at.offset == c.offset) return false;
    c = at;
    return true;
}

// Whether the text from `from` up to `to` has one of the characters of `set`.
bool skipped_any(const Cursor& from, const Cursor& to, string_view set) {
    string_view skipped = from.rest.substr(0, to.offset - from.offset);
    return skipped.find_first_of(set) != string_view::npos;
}

} // namespace

std::size_t spaces_len(string_view s) {
    std::size_t n = 0;
    while (n < s.size() && is_space(s[n])) ++n;
    return n;
}

void skip_spaces(Cursor& c) { c.skip(spaces_len(c.rest)); }

bool read_spaces(Cursor& c) {
    std::size_t n = spaces_len(c.rest);
    c.skip(n);
    return n > 0;
}

bool read_continuation(Cursor& c) {
    if (!may_continue(c.rest)) return false;
    Cursor at = c;
    skip_blank(at);
    if (!at.eat('+')) return false;
    skip_spaces(at);
    c = at;
    return true;
}

bool read_item_sep(Cursor& c) { return read_continuation(c) || read_spaces(c); }

void skip_optional_sep(Cursor& c) {
    Cursor after_spaces = c;
    skip_spaces(after_spaces);
    // (a `+` line can only start with one of these, after the spaces)
    if (starts_with_any(after_spaces.rest, "\n$*+") && read_continuation(c)) return;
    c = after_spaces;
}

bool read_node_sep(Cursor& c) { return read_separator(c, {true, false}); }
bool read_mos_sep(Cursor& c) { return read_separator(c, {true, true}); }
bool read_list_sep(Cursor& c) { return read_separator(c, {false, false}); }

bool read_trailing_commas(Cursor& c) {
    Cursor at = c;
    if (!read_list_sep(at) || !skipped_any(c, at, ",")) return false;
    c = at;
    return true;
}

bool read_close_parens(Cursor& c) {
    Cursor at = c;
    skip_spaces(at);
    if (!at.eat(')')) return false;
    // more `)`, each after spaces
    for (;;) {
        Cursor more = at;
        skip_spaces(more);
        if (!more.eat(')')) break;
        at = more;
    }
    c = at;
    return true;
}

bool read_trailing_delims(Cursor& c) {
    // (a quick test first: most lists end with a line break or a comment)
    if (!starts_with_any(trim_spaces_start(c.rest), "(),\n+")) return false;
    Cursor at = c;
    if (!read_node_sep(at) || !skipped_any(c, at, "(),")) return false;
    c = at;
    return true;
}

Span trimmed_span_between(const Cursor& from, const Cursor& to) {
    string_view text = from.rest.substr(0, to.offset - from.offset);
    std::size_t lead = 0;
    while (lead < text.size() && (text[lead] == ' ' || text[lead] == '\t')) ++lead;
    std::size_t len = trim_end(text.substr(lead)).size();
    std::size_t start = from.offset + lead;
    return Span(start, start + len, from.line);
}

void skip_eq_sep(Cursor& c) {
    skip_spaces(c);
    if (c.peek() != '\n' && c.peek() != '$') return;
    Cursor at = c;
    skip_blank(at);
    if (!at.eat('+')) return;
    skip_spaces(at);
    c = at;
}

} // namespace spice
