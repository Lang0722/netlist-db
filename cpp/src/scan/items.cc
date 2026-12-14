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

// The key of a `.param` item
struct ParamKey {
    Span text;
    // A name that a parameter can have: it starts with a letter or `_`.
    // Not so: a name that starts otherwise (`5`, a key only before a `=`),
    // or a name with a group in parentheses right after it (`f(x)`, a
    // malformed function, or `v(a)`).
    bool is_name = false;
};

// The name at `c`, with the group in parentheses right after it when the
// group closes on its line.
bool read_param_key(Cursor& c, ParamKey& key) {
    if (starts_comparison(c)) return false;
    const Cursor start = c;
    if (!read_name(c, key.text)) return false;
    if (c.starts_with('(')) {
        std::size_t group = balanced_group_len(c.rest);
        if (group != kNotFound) {
            c.skip(group);
            key.text = span_between(start, c);
            key.is_name = false;
            return true;
        }
    }
    key.is_name = starts_with_letter_or_underscore(text_at(start, key.text));
    return true;
}

// Whether the value read from `start` up to `end` is the key of the next
// `.param` item: it is one name, and a lone `=` follows it (after spaces,
// or on a `+` line).
bool starts_next_item(const Cursor& start, const Cursor& end) {
    // (the test of the `=` first: a value that no `=` follows pays only it)
    Cursor after = end;
    skip_optional_sep(after);
    bool lone_eq = after.starts_with('=') && after.peek(1) != '=';
    if (!lone_eq) return false;
    Cursor name_end = start;
    Span name;
    return read_name(name_end, name) && name_end.offset == end.offset;
}

// When the value `v`, read from `start` up to `c`, is one word and a group
// in parentheses follows it after spaces: the word and the group are one
// call (`OPTxxx (init, min, max)`), and `c` moves after the group.
void take_call_after_space(const Cursor& start, Cursor& c, Value& v) {
    if (!v.is_expr() || starts_with_any(start.rest, "'\"")) return;
    string_view word = text_at(start, v.as_expr());
    if (word.empty() || !is_ascii_letter(word.front()) || key_run_len(word) != word.size()) return;
    Cursor group = c;
    skip_spaces(group);
    if (!group.starts_with('(')) return;
    std::size_t len = balanced_group_len(group.rest);
    if (len == kNotFound) return;
    group.skip(len);
    v = Value::expr(Span(v.as_expr().start, group.offset, v.as_expr().line));
    c = group;
}

// The value after the `=` of a `.param` item. False when the item has
// none: no value reads at `c`, or the word that reads there is the key of
// the next item (`b` of `.param a= b=1`).
bool read_param_value(Cursor& c, Value& value) {
    const Cursor start = c;
    Cursor at = start;
    if (!read_assigned_value(at, value) || starts_next_item(start, at)) return false;
    take_call_after_space(start, at, value);
    c = at;
    return true;
}

// `name=value`, or a name with no value (see ParamItem::Kind::NoValue).
// Only a key that is a name can have no value: `.param 5` and
// `.param f(x)=` fail.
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
    // The item ends after the name, or after the `=`, so the statement
    // goes on with the next item.
    item.kind = ParamItem::Kind::NoValue;
    item.name = key.text;
    c = has_eq ? after_eq : after_key;
    return true;
}

// The body of a function without quotes: a formula, whose group can go on
// on a `+` line, or else an assigned formula, whose group can hold spaces.
bool read_function_body(Cursor& c, Span& body) {
    Cursor at = c;
    if (read_formula(at, body) && !at.starts_with('(')) {
        c = at;
        return true;
    }
    return read_assigned_formula(c, body);
}

// `f(a,b)='a*b'`
bool read_param_function(Cursor& c, ParamFunction& function) {
    Cursor at = c;
    ParamFunction f;
    if (!read_name(at, f.name) || !at.eat('(')) return false;
    // The arguments: keys with `,` between them. The list can be empty.
    for (;;) {
        Cursor arg = at;
        if (!f.args.empty() && !arg.eat(',')) break;
        skip_optional_sep(arg);
        Span name;
        if (!read_key(arg, name)) break;
        skip_optional_sep(arg);
        f.args.push_back(name);
        at = arg;
    }
    if (!at.eat(')')) return false;
    bool has_body = read_equal(at, [&](Cursor& body) {
        return read_quoted_expr(body, f.body) || read_function_body(body, f.body);
    });
    if (!has_body) return false;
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
    // An item does not start with an operator of a conditional value, so
    // `.option x = a > b` fails on `> b`, as a `.param` line does.
    if (starts_with_any(c.rest, "<>!|:")) return false;

    // `name="string"`
    Cursor at = c;
    Span name;
    Span text;
    if (read_name(at, name) &&
        read_equal(at, [&](Cursor& value) { return read_quoted(value, '"', text); })) {
        option = Option{name, Value::expr(text)};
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

    // A `=` after the last name: it is the key of the first parameter.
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
