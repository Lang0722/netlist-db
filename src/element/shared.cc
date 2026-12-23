#include "element/shared.h"

#include "scan/items.h"
#include "scan/lines.h"
#include "scan/number.h"
#include "scan/separators.h"
#include "scan/values.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

using std::string_view;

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

bool read_words(Cursor& c, std::vector<Span>& words, std::vector<KeyValue>& params,
                Failure& failure) {
    if (read_ports_params(c, words, params)) return true;
    Cursor at = c;
    read_node_sep(at); // (no node comes after it)
    return failure.syntax(at);
}

bool read_nodes_params(Cursor& c, std::vector<Span>& nodes, std::vector<KeyValue>& params,
                       Failure& failure) {
    if (!read_words(c, nodes, params, failure)) return false;
    if (!params.empty() || words_end(c, failure)) return true;
    nodes.clear();
    return false;
}

bool words_end(const Cursor& c, Failure& failure) {
    Cursor next;
    if (statement_ends(c, next)) return true;
    Cursor after = next;
    Span key;
    if (after.eat('=') || (read_name(after, key) && eq_follows(after))) return true;
    return failure.at_place(messages::trailing_text(), next);
}

bool eq_follows(const Cursor& c) {
    Cursor at = c;
    skip_optional_sep(at);
    return at.starts_with('=');
}

void read_args(Cursor& c, std::vector<Value>& positional, std::vector<KeyValue>& params) {
    for (;;) {
        KeyValue kv;
        if (read_after_sep(c, [&](Cursor& at) { return read_key_value(at, kv); })) {
            params.push_back(kv);
            continue;
        }
        Value value;
        if (read_after_sep(c, [&](Cursor& at) { return read_value(at, value); })) {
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
