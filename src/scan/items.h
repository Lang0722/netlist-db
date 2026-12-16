// Items made of several words: `key=value` parameters, `.param` items and
// functions, `.option` items, `V(n)` and `I(n)` probes, and the nodes and
// parameters of an element or `.subckt` line.
#pragma once

#include <vector>

#include "scan/cursor.h"
#include "scan/separators.h"
#include "spice/tree.h"

namespace spice {

// `=` and then what `read` reads. The `=` and the value can be on the next
// `+` line.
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

// `key=value`. No key starts with `<` or `>`: after a value and a space,
// such a text is a comparison (`.param z = c >= d`), which HSPICE rejects.
bool read_key_value(Cursor& c, KeyValue& kv);

// `key=value`, where the key can be any name.
bool read_name_value(Cursor& c, KeyValue& kv);

// One item of a `.param` statement
struct ParamItem {
    enum class Kind {
        Function, // `f(a,b)='a*b'`: see `function`
        Value,    // `name=value`: see `value`
        // A name with no value: `a` of `.param a b=1` or of `.param a= b=1`.
        // The parameter is not defined, and the statement warns. `name`
        // holds its name.
        NoValue,
    };
    Kind kind = Kind::Value;
    ParamFunction function;
    KeyValue value;
    Span name;
};

// One item of a `.param` statement: `name=value`, a name with no value, or
// a function definition `f(a,b)='a*b'`. In a function definition, spaces
// can stand around the arguments and around `=`, not between the name and
// `(`.
bool read_param_item(Cursor& c, ParamItem& item);

// One `.option` item: `name`, `name=value`, or `name="string"`. A string
// is kept as an expression, without its quotes.
bool read_option(Cursor& c, Option& option);

// `V(name)` or `I(name)`: `letter` (in lower case) in either case, then
// the name in parentheses.
bool read_probe(Cursor& c, char letter, Span& name);

// One word of a command that is kept as written: `key=value`, `V(name)`,
// `I(name)`, or a value.
bool read_token(Cursor& c, Token& token);

// The nodes (ports) and `key=value` parameters of an element or `.subckt`
// line: names up to the first one that has `=` after it, which is the key
// of the first parameter. At least one name.
bool read_ports_params(Cursor& c, std::vector<Span>& ports, std::vector<KeyValue>& params);

} // namespace spice
