#include "element/shared.h"

#include "scan/items.h"
#include "scan/lines.h"
#include "scan/number.h"
#include "scan/separators.h"
#include "scan/values.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// What `read` reads, with its text.
template <class Reader>
bool read_with_text(Cursor& c, TextValue& out, Reader read) {
    if (c.starts_with('*')) return false;
    const Cursor start = c;
    if (!read(c, out.value)) return false;
    out.text = span_between(start, c);
    return true;
}

// The index of the first byte of `s` from `from` that is not a space.
std::size_t after_spaces(string_view s, std::size_t from) {
    while (from < s.size() && is_space(s[from])) ++from;
    return from;
}

// The index of the end of the line of `s` that holds byte `from`.
std::size_t end_of_line(string_view s, std::size_t from) {
    std::size_t at = s.find('\n', from);
    return at == kNotFound ? s.size() : at;
}

} // namespace

bool read_two_nodes(Cursor& c, Span& n1, Span& n2) {
    Cursor at = c;
    if (!read_node_sep(at) || !read_name(at, n1)) return false;
    if (!read_node_sep(at) || !read_name(at, n2)) return false;
    read_close_parens(at); // optional
    c = at;
    return true;
}

bool read_text_value(Cursor& c, TextValue& out) {
    return read_with_text(c, out, read_value);
}

bool read_text_group_value(Cursor& c, TextValue& out) {
    return read_with_text(c, out, read_group_value);
}

bool eq_follows(const Cursor& c) {
    return c.peek(spaces_len(c.rest)) == '=';
}

bool is_quoted(const Cursor& line, Span text) {
    std::size_t at = text.start - line.offset;
    return at > 0 && (line.rest[at - 1] == '\'' || line.rest[at - 1] == '"');
}

void read_args(Cursor& c, std::vector<TextValue>& positional, std::vector<KeyValue>& params) {
    for (;;) {
        KeyValue kv;
        if (read_after_sep(c, [&](Cursor& at) { return read_key_value(at, kv); })) {
            params.push_back(kv);
            continue;
        }
        TextValue value;
        if (read_after_sep(c, [&](Cursor& at) { return read_text_value(at, value); })) {
            positional.push_back(value);
            continue;
        }
        return;
    }
}

bool no_value(const Cursor& c, string_view element, string_view key, Failure& failure) {
    Cursor next;
    if (statement_ends(c, next)) return failure.set(messages::no_value(element, key));
    return failure.at_place(messages::bad_value(element), c);
}

bool nothing_follows(string_view s) {
    // this line: spaces and a `$` comment
    std::size_t at = after_spaces(s, 0);
    if (at < s.size() && s[at] == '$') at = end_of_line(s, at);
    if (at == s.size()) return true;
    if (s[at] != '\n') return false;

    // `+` lines with only spaces and a comment
    at = after_spaces(s, at + 1);
    while (at < s.size() && s[at] == '+') {
        at = after_spaces(s, at + 1);
        if (at < s.size() && (s[at] == '$' || s[at] == '*')) at = end_of_line(s, at);
        if (at == s.size()) return true;
        if (s[at] != '\n') return false;
        at = after_spaces(s, at + 1);
    }
    // the next line: a line that a `+` line cannot follow
    bool can_go_on = at < s.size() && (s[at] == '*' || s[at] == '$' || s[at] == '\n');
    return !can_go_on;
}

bool gives_no_value(string_view word) {
    return equals_ignore_case(word, "off") || word == "+";
}

bool plain_word(string_view word, double& number) {
    // `(2u)`: the word in the parentheses
    if (word.size() >= 2 && word.front() == '(' && word.back() == ')') {
        word = trim_end(trim_start(word.substr(1, word.size() - 2)));
    }
    for (std::size_t k = 0; k < word.size();) {
        Char ch = first_char(word.substr(k));
        if (is_whitespace(ch.code) || ch.code == '(' || ch.code == ')' || ch.code == ',') {
            return false;
        }
        k += ch.len;
    }
    ScannedNumber n;
    if (!scan_number(word, n)) return false;
    if (starts_with_any(word.substr(n.len), "*/+-")) return false;
    number = n.value;
    return true;
}

} // namespace spice
