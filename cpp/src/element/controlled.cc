// E, F, G and H lines: the controlled sources. E and G are controlled by
// node voltages, F and H by the currents of voltage sources.
//
//     E1 o 0 [VCVS] in+ in- gain                    linear
//     E1 o 0 POLY(2) a 0 b 0  0 1 1                 polynomial
//     G1 o 0 PWL(1) a 0  0,0 1,1m                   piecewise linear
//     E1 o 0 VOL='v(a)*2'                           behavioral
//     F1 o 0 [CCCS] vsense gain
//     F1 o 0 POLY(2) v1 v2  0 1 1
//
// The forms DELAY, LAPLACE, POLE, FREQ, OPAMP and TRANSFORMER are not
// read: `is_unsupported_controlled_form` finds them, so that they are
// reported instead of being misread as nodes.
#include <memory>
#include <string_view>

#include "element/element.h"
#include "element/families.h"
#include "scan/items.h"
#include "scan/separators.h"
#include "scan/values.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

bool is_one_of(string_view word, std::initializer_list<string_view> words) {
    for (string_view w : words) {
        if (equals_ignore_case(word, w)) return true;
    }
    return false;
}

bool is_controlled_keyword(string_view word) {
    return is_one_of(word, {"vcvs", "vccs", "cccs", "ccvs", "vcr", "vccap"});
}
bool is_unsupported_form(string_view word) {
    return is_one_of(word, {"delay", "laplace", "pole", "freq", "opamp", "transformer"});
}
bool is_pwl_function(string_view word) {
    return is_one_of(word, {"pwl", "npwl", "ppwl", "and", "nand", "or", "nor"});
}

// A node name after its separator.
bool read_node(Cursor& c, Span& node) {
    Cursor at = c;
    if (!read_node_sep(at) || !read_name(at, node)) return false;
    c = at;
    return true;
}

// The optional `VCVS`, `VCCS`, ... keyword after the two nodes.
bool read_controlled_keyword(Cursor& c, Span& keyword) {
    Span word;
    bool found = read_after_sep(c, [&](Cursor& at) {
        const Cursor start = at;
        return read_key(at, word) && is_controlled_keyword(text_at(start, word));
    });
    if (found) keyword = word;
    return found;
}

// `NAME(n)`, where `accept` takes the word `NAME`.
bool read_counted_function(Cursor& c, bool (*accept)(string_view), Span& name,
                           std::size_t& count) {
    Cursor at = c;
    if (!read_key(at, name) || !accept(text_at(c, name))) return false;
    skip_optional_sep(at);
    if (!at.eat('(')) return false;
    skip_optional_sep(at);
    if (!read_integer(at, count)) return false;
    skip_optional_sep(at);
    if (!at.eat(')')) return false;
    c = at;
    return true;
}

bool is_poly(string_view word) { return equals_ignore_case(word, "poly"); }

// When the word after a separator at `c` is the keyword of a form that is
// not read: the keyword, and its place.
bool unsupported_form_at(const Cursor& c, string_view& keyword, Pos& pos) {
    Cursor at = c;
    if (!read_item_sep(at)) return false;
    const Cursor word_start = at;
    Span word;
    if (!read_key(at, word) || !is_unsupported_form(text_at(word_start, word))) return false;
    keyword = text_at(word_start, word);
    pos = word_start.pos();
    return true;
}

// A coefficient: a value that does not start a `key=value` parameter.
bool read_coeff(Cursor& c, Value& value) {
    Cursor at = c;
    KeyValue kv;
    if (read_key_value(at, kv)) return false;
    return read_value(c, value);
}

// The `n` inputs of a `POLY(n)` or `PWL(n)` form: `n` voltage sources when
// `by_current` (F, H), else `n` node pairs.
bool read_inputs(Cursor& c, std::size_t n, bool by_current, ControlledSource& source) {
    for (std::size_t k = 0; k < n; ++k) {
        Span first, second;
        if (!read_node(c, first)) return false;
        if (by_current) {
            source.ctrl_sources.push_back(first);
            continue;
        }
        if (!read_node(c, second)) return false;
        source.ctrl_nodes.emplace_back(first, second);
    }
    return true;
}

// The points of a piecewise-linear source, written `x1,y1 x2,y2`,
// `(x1,y1) (x2,y2)` or `x1 y1 x2 y2`, with its parameters (`DELTA=`,
// `SMOOTH=`, ...) among them.
bool read_pwl_points(Cursor& c, ControlledPwl& pwl, std::vector<KeyValue>& params) {
    std::vector<Value> coords;
    for (;;) {
        Cursor at = c;
        if (!read_node_sep(at)) break;
        KeyValue kv;
        Value value;
        if (read_key_value(at, kv)) {
            params.push_back(kv);
        } else if (read_value(at, value)) {
            coords.push_back(value);
        } else {
            break;
        }
        c = at;
    }
    read_trailing_delims(c); // optional
    if (coords.empty() || coords.size() % 2 != 0) return false;
    for (std::size_t k = 0; k < coords.size(); k += 2) {
        pwl.points.emplace_back(coords[k], coords[k + 1]);
    }
    return true;
}

// The linear form: one voltage source (F, H) or one node pair (E, G), and
// the gain.
bool read_linear(Cursor& c, bool by_current, ControlledSource& source) {
    Span first, second;
    if (!read_node(c, first)) return false;
    if (by_current) {
        source.ctrl_sources.push_back(first);
    } else {
        if (!read_node(c, second)) return false;
        source.ctrl_nodes.emplace_back(first, second);
    }
    Value gain;
    if (!read_node_sep(c) || !read_value(c, gain)) return false;
    source.coeffs.push_back(gain);
    return true;
}

// What controls the source, after its nodes and its keyword: one of the
// forms at the top of this file.
bool read_control(Cursor& c, ControlledSource& source) {
    bool by_current = source.kind == 'F' || source.kind == 'H';
    Span function;
    std::size_t n = 0;

    if (read_after_sep(c, [&](Cursor& at) {
            return read_counted_function(at, is_poly, function, n);
        })) {
        source.has_poly = true;
        source.poly = n;
        if (!read_inputs(c, n, by_current, source)) return false;
        Value coeff;
        while (read_after_sep(c, [&](Cursor& at) { return read_coeff(at, coeff); })) {
            source.coeffs.push_back(coeff);
        }
        return true;
    }

    if (read_after_sep(c, [&](Cursor& at) {
            return read_counted_function(at, is_pwl_function, function, n);
        })) {
        if (!read_inputs(c, n, by_current, source)) return false;
        source.pwl = std::make_unique<ControlledPwl>();
        source.pwl->function = function;
        source.pwl->dimensions = n;
        return read_pwl_points(c, *source.pwl, source.params);
    }

    // Behavioral (`VOL='...'`, `CUR='...'`): the parameters are read by
    // the caller.
    Cursor at = c;
    KeyValue kv;
    if (read_after_sep(at, [&](Cursor& item) { return read_key_value(item, kv); })) return true;

    return read_linear(c, by_current, source);
}

} // namespace

bool is_unsupported_controlled_form(const Cursor& c, string_view& keyword, Pos& pos) {
    Cursor at = c;
    Span word;
    if (!read_name(at, word)) return false;
    char letter = ascii_lower(c.peek());
    if (letter != 'e' && letter != 'f' && letter != 'g' && letter != 'h') return false;
    // the two nodes and the optional keyword
    for (int node = 0; node < 2; ++node) {
        if (!read_after_sep(at, [&](Cursor& n) { return read_name(n, word); })) return false;
    }
    read_controlled_keyword(at, word); // optional
    return unsupported_form_at(at, keyword, pos);
}

bool read_controlled_source(const Cursor&, Cursor& c, ControlledSource& source,
                            Failure& failure) {
    // (nodes can be delimited by `(`, `)` and `,`: `E1 o 0 (p,n) 1`)
    if (!read_node(c, source.n1) || !read_node(c, source.n2)) return failure.syntax(c);
    read_controlled_keyword(c, source.keyword); // optional

    string_view unsupported;
    Pos pos;
    if (unsupported_form_at(c, unsupported, pos)) return failure.syntax(c);

    if (!read_control(c, source)) return failure.syntax(c);
    KeyValue kv;
    while (read_after_sep(c, [&](Cursor& at) { return read_key_value(at, kv); })) {
        source.params.push_back(kv);
    }
    return true;
}

} // namespace spice
