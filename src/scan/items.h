// Items made of several words: `key=value` parameters, `.param` items and
// functions, `.option` items, `V(n)` and `I(n)` probes, and the nodes and
// parameters of an element or `.subckt` line.
#pragma once

#include <vector>

#include "scan/cursor.h"
#include "scan/separators.h"
#include "spice/tree.h"

namespace spice {

// `=` and then what `read` reads; either can be on the next `+` line
template <class Reader>
bool read_equal(Cursor& c, Reader read) {
    Cursor at = c;
    skip_optional_sep(at);
    if (!at.eat('=')) return false;
    skip_eq_sep(at);
    if (!read(at)) return false;
    c = at;
    return true;
}

// Adds to `items` what `read` reads after each separator, up to the first text
// that it does not read
template <class Item, class Reader>
void read_each(Cursor& c, std::vector<Item>& items, Reader read) {
    for (;;) {
        Cursor next = c;
        Item item;
        if (!read_node_sep(next) || !read(next, item)) return;
        items.push_back(item);
        c = next;
    }
}

// `key=value`. No key starts with `<` or `>`: after a value and a space such
// a text is a comparison (`.param z = c >= d`), which HSPICE rejects.
bool read_key_value(Cursor& c, KeyValue& kv);

// `key=value`, where the key can be any name
bool read_name_value(Cursor& c, KeyValue& kv);

// The first item of `params` with the key `key`, or null
const KeyValue* find_key(const Cursor& c, const std::vector<KeyValue>& params,
                         std::string_view key);

struct ParamItem {
    enum class Kind {
        Function, // `f(a,b)='a*b'`: see `function`
        Value,    // `name=value`: see `value`
        // `a` of `.param a b=1` or `.param a= b=1`: not defined, and the
        // statement warns; see `name`
        NoValue,
    };
    Kind kind = Kind::Value;
    ParamFunction function;
    KeyValue value;
    Span name;
};

// In a function definition spaces can stand around the arguments and `=`,
// not between the name and `(`.
bool read_param_item(Cursor& c, ParamItem& item);

// `name`, `name=value`, or `name="string"` (kept as an expression without
// its quotes)
bool read_option(Cursor& c, Option& option);

// `V(name)` or `I(name)`: `letter` (lower case) in either case
bool read_probe(Cursor& c, char letter, Span& name);

// The nodes and `key=value` parameters of an element or `.subckt` line: names
// up to the first one with `=` after it, the first key. At least one name. When
// the value of that key does not read, `c` is at its `=`.
bool read_ports_params(Cursor& c, std::vector<Span>& ports, std::vector<KeyValue>& params);

} // namespace spice
