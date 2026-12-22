// E, F, G and H lines: E and G are controlled by node voltages, F and H by
// the currents of voltage sources.
//     E1 o 0 [VCVS] in+ in- gain                    linear
//     E1 o 0 POLY(2) a 0 b 0  0 1 1                 polynomial
//     G1 o 0 PWL(1) a 0  0,0 1,1m                   piecewise linear
//     E1 o 0 VOL='v(a)*2'                           behavioral
//     F1 o 0 [CCCS] vsense gain
//     F1 o 0 POLY(2) v1 v2  0 1 1
//
// DELAY, LAPLACE, POLE, FREQ, OPAMP and TRANSFORMER are not read; they are
// reported rather than misread as nodes.
#include <memory>
#include <string_view>

#include "element/element.h"
#include "element/families.h"
#include "element/shared.h"
#include "scan/items.h"
#include "scan/separators.h"
#include "scan/values.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

bool is_controlled_keyword(string_view word) {
    return is_one_of(word, {"vcvs", "vccs", "cccs", "ccvs", "vcr", "vccap"});
}
bool is_unsupported_form(string_view word) {
    return is_one_of(word, {"delay", "laplace", "pole", "freq", "opamp", "transformer"});
}
bool is_pwl_function(string_view word) {
    return is_one_of(word, {"pwl", "npwl", "ppwl", "and", "nand", "or", "nor"});
}

// The next word, when `accept` takes it
bool read_keyword(Cursor& c, bool (*accept)(string_view), Span& keyword) {
    Span word;
    bool found = read_after_sep(c, [&](Cursor& at) {
        const Cursor start = at;
        return read_key(at, word) && accept(text_at(start, word));
    });
    if (found) keyword = word;
    return found;
}

// `NAME(n)`, where `accept` takes `NAME`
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

// A value that is not the key of a `key=value`
bool read_coeff(Cursor& c, Value& value) {
    Cursor at = c;
    if (!read_value(at, value) || eq_follows(at)) return false;
    c = at;
    return true;
}

// `n` voltage sources when `by_current` (F, H), else `n` node pairs
bool read_inputs(Cursor& c, std::size_t n, bool by_current, ControlledSource& source,
                 Failure& failure) {
    for (std::size_t k = 0; k < n; ++k) {
        Span first, second;
        if (!read_node(c, first, failure)) return false;
        if (by_current) {
            source.ctrl_sources.push_back(first);
            continue;
        }
        if (!read_node(c, second, failure)) return false;
        source.ctrl_nodes.emplace_back(first, second);
    }
    return true;
}

// `x1,y1 x2,y2`, `(x1,y1) (x2,y2)` or `x1 y1 x2 y2`, with parameters
// (`DELTA=`, `SMOOTH=`, ...) among them. Fails with no point or half a point.
bool read_pwl_points(Cursor& c, ControlledPwl& pwl, std::vector<KeyValue>& params,
                     Failure& failure) {
    const Cursor start = c;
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
    if (coords.empty() || coords.size() % 2 != 0) return failure.syntax(start);
    for (std::size_t k = 0; k < coords.size(); k += 2) {
        pwl.points.emplace_back(coords[k], coords[k + 1]);
    }
    return true;
}

// One voltage source (F, H) or node pair (E, G), and the gain
bool read_linear(Cursor& c, bool by_current, ControlledSource& source, Failure& failure) {
    if (!read_inputs(c, 1, by_current, source, failure)) return false;
    Value gain;
    if (!read_node_sep(c) || !read_value(c, gain)) return failure.syntax(c);
    source.coeffs.push_back(gain);
    return true;
}

// One of the forms at the top of this file
bool read_control(Cursor& c, ControlledSource& source, Failure& failure) {
    bool by_current = source.kind == 'F' || source.kind == 'H';
    Span function;
    std::size_t n = 0;

    if (read_after_sep(c, [&](Cursor& at) {
            return read_counted_function(at, is_poly, function, n);
        })) {
        source.has_poly = true;
        source.poly = n;
        if (!read_inputs(c, n, by_current, source, failure)) return false;
        Value coeff;
        while (read_after_sep(c, [&](Cursor& at) { return read_coeff(at, coeff); })) {
            source.coeffs.push_back(coeff);
        }
        return true;
    }

    if (read_after_sep(c, [&](Cursor& at) {
            return read_counted_function(at, is_pwl_function, function, n);
        })) {
        if (!read_inputs(c, n, by_current, source, failure)) return false;
        source.pwl = std::make_unique<ControlledPwl>();
        source.pwl->function = function;
        source.pwl->dimensions = n;
        return read_pwl_points(c, *source.pwl, source.params, failure);
    }

    // Behavioral (`VOL='...'`, `CUR='...'`): only parameters
    KeyValue kv;
    if (read_after_sep(c, [&](Cursor& at) { return read_key_value(at, kv); })) {
        source.params.push_back(kv);
        return true;
    }

    return read_linear(c, by_current, source, failure);
}

} // namespace

bool read_controlled_source(const Cursor& line, Cursor& c, ControlledSource& source,
                            Failure& failure) {
    if (!read_two_nodes(c, source.n1, source.n2, failure)) return false;
    read_keyword(c, is_controlled_keyword, source.keyword); // optional

    Span form;
    if (read_keyword(c, is_unsupported_form, form)) {
        return failure.at_word(messages::unsupported_source(text_at(line, form)), form);
    }

    if (!read_control(c, source, failure)) return false;
    KeyValue kv;
    while (read_after_sep(c, [&](Cursor& at) { return read_key_value(at, kv); })) {
        source.params.push_back(kv);
    }
    return true;
}

} // namespace spice
