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

} // namespace

bool read_node(Cursor& c, Span& node, Failure& failure) {
    Cursor at = c;
    if (!read_node_sep(at) || !read_name(at, node)) return failure.syntax(at);
    c = at;
    return true;
}

bool read_two_nodes(Cursor& c, Span& n1, Span& n2, Failure& failure) {
    Cursor at = c;
    if (!read_node(at, n1, failure) || !read_node(at, n2, failure)) return false;
    read_close_parens(at); // optional
    c = at;
    return true;
}

bool read_nodes_params(Cursor& c, std::vector<Span>& nodes, std::vector<KeyValue>& params,
                       Failure& failure) {
    if (read_ports_params(c, nodes, params)) return true;
    Cursor at = c;
    read_node_sep(at); // (no node comes after it)
    return failure.syntax(at);
}

bool read_text_value(Cursor& c, TextValue& out) {
    return read_with_text(c, out, read_value);
}

bool read_text_group_value(Cursor& c, TextValue& out) {
    return read_with_text(c, out, read_group_value);
}

bool eq_follows(const Cursor& c) {
    Cursor at = c;
    skip_optional_sep(at);
    return at.starts_with('=');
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
    if (at < s.size() && s[at] == '$') at += line_len(s.substr(at));
    if (at == s.size()) return true;
    if (s[at] != '\n') return false;

    // `+` lines with only spaces and a comment
    at = after_spaces(s, at + 1);
    while (at < s.size() && s[at] == '+') {
        at = after_spaces(s, at + 1);
        if (at < s.size() && (s[at] == '$' || s[at] == '*')) at += line_len(s.substr(at));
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

bool has_model_name_chars(string_view word) {
    while (!word.empty()) {
        Char ch = first_char(word);
        if (!is_alphanumeric(ch.code) && ch.code != '_' && ch.code != '.' && ch.code != ':') {
            return false;
        }
        word.remove_prefix(ch.len);
    }
    return true;
}

bool is_name_word(string_view word) {
    ScannedNumber n;
    return !word.empty() && !scan_number(word, n) && has_model_name_chars(word);
}

} // namespace spice
