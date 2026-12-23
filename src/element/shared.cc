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

bool read_words(Cursor& c, std::vector<Span>& words, Failure& failure) {
    for (Cursor at = c;; c = at) {
        Span word;
        if (!read_node_sep(at) || !read_name(at, word)) return !words.empty() || failure.syntax(at);
        if (eq_follows(at)) return !words.empty() || failure.syntax(c);
        words.push_back(word);
    }
}

bool read_nodes_params(Cursor& c, std::vector<Span>& nodes, std::vector<KeyValue>& params,
                       Failure& failure) {
    if (!read_ports_params(c, nodes, params)) {
        Cursor at = c;
        read_node_sep(at); // (no node comes after it)
        return failure.syntax(at);
    }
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

void read_args(Cursor& c, ListKey list, std::vector<Value>& positional,
               std::vector<KeyValue>& params) {
    for (;;) {
        Cursor at = c;
        KeyValue kv;
        Value value;
        if (!read_node_sep(at)) break;
        if (read_list(at, list, params)) {
            c = at;
            continue;
        }
        if (read_key_value(at, kv)) {
            params.push_back(kv);
        } else if (read_value(at, value) && !eq_follows(at)) {
            if (!gives_no_value(text_at(at, value.text()))) positional.push_back(value);
        } else {
            break;
        }
        c = at;
    }
    read_trailing_delims(c); // optional
}

bool read_list(Cursor& c, ListKey list, std::vector<KeyValue>& params) {
    if (list.count == 0 || ascii_lower(c.peek()) != list.name.front()) return false;
    Cursor at = c;
    KeyValue item;
    if (!read_name(at, item.key) || !equals_ignore_case(text_at(c, item.key), list.name) ||
        !read_equal(at, [&](Cursor& value) {
            if (value.starts_with('(')) read_node_sep(value);
            return read_assigned_value(value, item.value);
        })) {
        return false;
    }
    params.push_back(item);
    c = at;
    for (std::size_t count = 1; count < list.count; ++count) {
        if (!read_node_sep(at) || !read_assigned_value(at, item.value) || eq_follows(at)) break;
        if (gives_no_value(text_at(at, item.value.text()))) break;
        params.push_back(item);
        c = at;
    }
    read_close_parens(c); // optional
    return true;
}

bool no_value(const Cursor& c, string_view element, string_view key, Failure& failure) {
    Cursor next;
    if (statement_ends(c, next)) return failure.set(messages::no_value(element, key));
    return failure.at_place(messages::bad_value(element), c);
}

bool gives_no_value(string_view word) {
    return equals_ignore_case(word, "off") || word == "+";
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
