#include "scan/items.h"

#include "scan/lines.h"
#include "scan/values.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

bool starts_comparison(const Cursor& c) { return c.starts_with('<') || c.starts_with('>'); }

// ---------------------------------------------------------- `.param` items

struct ParamKey {
    Span text;
    // It starts with a letter or `_`: not `5`, a key only before a `=`
    bool is_name = false;
};

bool read_param_key(Cursor& c, ParamKey& key) {
    if (starts_comparison(c)) return false;
    const Cursor start = c;
    if (!read_name(c, key.text)) return false;
    key.is_name = starts_with_letter_or_underscore(text_at(start, key.text));
    return true;
}

// Whether the value read from `start` to `end` is the key of the next
// `.param` item: one name with a lone `=` after it (after spaces, or on a
// `+` line)
bool starts_next_item(const Cursor& start, const Cursor& end) {
    // The `=` first: a value that no `=` follows pays only that test
    Cursor after = end;
    skip_optional_sep(after);
    bool lone_eq = after.starts_with('=') && after.peek(1) != '=';
    if (!lone_eq) return false;
    Cursor name_end = start;
    Span name;
    return read_name(name_end, name) && name_end.offset == end.offset;
}

// A word with a group in parentheses after spaces is one call
// (`OPTxxx (init, min, max)`): `v`, read from `start` to `c`, takes the group.
void take_call_after_space(const Cursor& start, Cursor& c, Value& v) {
    if (!v.is_expr() || starts_with_any(start.rest, "'\"")) return;
    string_view word = text_at(start, v.text());
    if (word.empty() || !is_ascii_letter(word.front()) || key_run_len(word) != word.size()) return;
    Cursor group = c;
    skip_spaces(group);
    if (!group.starts_with('(')) return;
    std::size_t len = balanced_group_len(group.rest);
    if (len == kNotFound) return;
    group.skip(len);
    v = Value::expr(Span(v.text().start, group.offset, v.text().line));
    c = group;
}

// False when no value reads at `c`, or the word there is the key of the next
// item (`b` of `.param a= b=1`)
bool read_param_value(Cursor& c, Value& value) {
    const Cursor start = c;
    Cursor at = start;
    if (!read_assigned_value(at, value) || starts_next_item(start, at)) return false;
    take_call_after_space(start, at, value);
    c = at;
    return true;
}

// `name=value`, or a name with no value (ParamItem::Kind::NoValue). Only a
// key that is a name can have no value: `.param 5` fails.
bool read_param_assignment(Cursor& c, ParamItem& item) {
    Cursor at = c;
    ParamKey key;
    if (!read_param_key(at, key)) return false;
    const Cursor after_key = at;

    skip_optional_sep(at);
    bool has_eq = at.eat('=');
    const Cursor after_eq = at;
    if (has_eq) {
        skip_eq_sep(at);
        Value value;
        if (read_param_value(at, value)) {
            item.kind = ParamItem::Kind::Value;
            item.value = KeyValue{key.text, value};
            c = at;
            return true;
        }
    }
    if (!key.is_name) return false;
    // The statement goes on with the next item
    item.kind = ParamItem::Kind::NoValue;
    item.name = key.text;
    c = has_eq ? after_eq : after_key;
    return true;
}

// A formula (a group can go on on a `+` line), or else an assigned formula
// (a group can hold spaces)
bool read_function_body(Cursor& c, Span& body) {
    Cursor at = c;
    if (read_formula(at, body) && !at.starts_with('(')) {
        c = at;
        return true;
    }
    return read_assigned_formula(c, body);
}

// The arguments after the `(` of a function, and its `)`: the text between
// the commas, which can go on on a `+` line; none for `()`
bool read_function_args(Cursor& c, std::vector<Span>& args) {
    for (;;) {
        skip_optional_sep(c);
        const Cursor start = c;
        Cursor end = c; // after the last character that is no space
        std::size_t depth = 0;
        while (depth > 0 || !starts_with_any(c.rest, ",)")) {
            const char ch = c.peek();
            if (c.at_end() || ch == '\'' || ch == '"') return false;
            if (is_space(ch) || ch == '\n') {
                const std::size_t before = c.offset;
                skip_optional_sep(c);
                if (c.offset == before) return false; // the statement ends
                continue;
            }
            if (ch == '(') ++depth;
            if (ch == ')') --depth;
            c.skip(1);
            end = c;
        }
        if (end.offset > start.offset) args.push_back(span_between(start, end));
        if (c.eat(')')) return true;
        c.skip(1);
    }
}

// `f(a,b)='a*b'`
bool read_param_function(Cursor& c, ParamFunction& function) {
    Cursor at = c;
    ParamFunction f;
    if (!read_name(at, f.name) || !at.eat('(') || !read_function_args(at, f.args)) return false;
    Span body;
    bool quoted = false;
    bool has_body = read_equal(at, [&](Cursor& text) {
        quoted = read_quoted_expr(text, body);
        if (quoted || read_function_body(text, body)) return true;
        Value value; // in `"..."`
        if (!read_assigned_value(text, value)) return false;
        body = value.text();
        quoted = value.quoted();
        return true;
    });
    if (!has_body) return false;
    f.body = Value::expr(body, quoted);
    function = std::move(f);
    c = at;
    return true;
}

} // namespace

bool read_name_value(Cursor& c, KeyValue& kv) {
    Cursor at = c;
    KeyValue item;
    if (!read_name(at, item.key)) return false;
    bool has_value =
        read_equal(at, [&](Cursor& value) { return read_assigned_value(value, item.value); });
    if (!has_value) return false;
    kv = item;
    c = at;
    return true;
}

bool read_key_value(Cursor& c, KeyValue& kv) {
    return !starts_comparison(c) && read_name_value(c, kv);
}

bool read_param_item(Cursor& c, ParamItem& item) {
    if (read_param_function(c, item.function)) {
        item.kind = ParamItem::Kind::Function;
        return true;
    }
    return read_param_assignment(c, item);
}

bool read_option(Cursor& c, Option& option) {
    // `.option x = a > b` fails on `> b`, as a `.param` line does
    if (starts_with_any(c.rest, "<>!|:")) return false;

    // `name="string"`
    Cursor at = c;
    Span name;
    Span text;
    if (read_name(at, name) &&
        read_equal(at, [&](Cursor& value) { return read_quoted(value, '"', text); })) {
        option = Option{name, Value::expr(text, true)};
        c = at;
        return true;
    }
    KeyValue kv;
    if (read_key_value(c, kv)) {
        option = Option{kv.key, kv.value};
        return true;
    }
    if (read_name(c, name)) {
        option = Option{name, Value()};
        return true;
    }
    return false;
}

bool read_probe(Cursor& c, char letter, Span& name) {
    Cursor at = c;
    if (ascii_lower(at.peek()) != letter) return false;
    at.skip(1);
    skip_optional_sep(at);
    if (!at.eat('(')) return false;
    skip_optional_sep(at);
    Span node;
    if (!read_name(at, node)) return false;
    skip_optional_sep(at);
    if (!at.eat(')')) return false;
    name = node;
    c = at;
    return true;
}

bool read_token(Cursor& c, Token& token) {
    KeyValue kv;
    if (read_key_value(c, kv)) {
        token = Token{Token::Kind::KeyValue, kv.key, kv.value};
        return true;
    }
    Span name;
    if (read_probe(c, 'v', name)) {
        token = Token{Token::Kind::V, name, Value()};
        return true;
    }
    if (read_probe(c, 'i', name)) {
        token = Token{Token::Kind::I, name, Value()};
        return true;
    }
    Value value;
    if (read_value(c, value)) {
        token = Token{Token::Kind::Value, Span::none(), value};
        return true;
    }
    return false;
}

bool read_ports_params(Cursor& c, std::vector<Span>& ports, std::vector<KeyValue>& params) {
    Cursor at = c;
    std::vector<Span> names;
    names.reserve(8);
    for (;;) {
        Cursor next = at;
        Span name;
        if (!read_node_sep(next) || !read_name(next, name)) break;
        names.push_back(name);
        at = next;
    }
    if (names.empty()) return false;

    // A `=` after the last name makes it the key of the first parameter
    std::vector<KeyValue> items;
    Value first_value;
    bool has_params =
        read_equal(at, [&](Cursor& value) { return read_assigned_value(value, first_value); });
    if (has_params) {
        items.push_back(KeyValue{names.back(), first_value});
        names.pop_back();
        for (;;) {
            Cursor next = at;
            KeyValue kv;
            if (!read_node_sep(next) || !read_key_value(next, kv)) break;
            items.push_back(kv);
            at = next;
        }
    }
    read_trailing_delims(at); // optional
    ports = std::move(names);
    params = std::move(items);
    c = at;
    return true;
}

} // namespace spice
