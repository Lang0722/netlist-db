// E, F, G and H lines: E and G are controlled by node voltages, F and H by the currents
// of voltage sources.
//     E1 o 0 [VCVS] in+ in- gain              one number is the gain, more are a polynomial
//     F1 o 0 [CCCS] vsense gain
//     E1 o 0 POLY(2) a 0 b 0  0 1 1
//     G1 o 0 PWL(1) a 0  0,0 1,1m             also NPWL, PPWL and the gates: AND(2), ...
//     E1 o 0 VOL='v(a)*2'                     only keys
//     E1 o 0 LAPLACE a 0  1 2u / 1 1u 3p      also POLE, ZTRANS: `/` before the denominator
//     E1 o 0 FREQ a 0  1k,0,0 10k,-3,-45
//     G1 o 0 FOSTER a 0  1m 0 (1k,0)/(-1meg,0)
//     E1 o 0 DELAY a 0 TD=1n
//     E1 o 0 OPAMP a b                        or `a b LEVEL=1`
//     E1 o 0 TRANSFORMER a b 2                or `a b LEVEL=2 2`
//     E1 o 0 NOISE DATA=table
//     E1 o 0 VMRF i+ i- q+ q- FREQ=1g         a carrier with two inputs that modulate it
// The numbers can have keys before and after them, not between (deck `e_pwl_words`).
#include <algorithm>
#include <iterator>
#include <string_view>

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
using Form = ControlledSource::Form;

bool is_element_keyword(string_view word) {
    return is_one_of(word, {"vcvs", "vccs", "cccs", "ccvs", "vcr", "vccap"});
}

// The next word, when it is the optional keyword of the line
void read_element_keyword(Cursor& c, Span& keyword) {
    Cursor at = c;
    Span word;
    if (!read_after_sep(at, [&](Cursor& text) { return read_key(text, word); })) return;
    if (!is_element_keyword(text_at(c, word))) return;
    keyword = word;
    c = at;
}

// A `key=` comes next
bool key_follows(const Cursor& c) {
    Cursor at = c;
    Span word;
    return read_node_sep(at) && read_name(at, word) && eq_follows(at);
}

// The `(n)` of `poly(n)`
bool read_count(Cursor& c, std::size_t& count) {
    Cursor at = c;
    skip_optional_sep(at);
    if (!at.eat('(')) return false;
    skip_optional_sep(at);
    if (!read_integer(at, count)) return false;
    skip_optional_sep(at);
    if (!at.eat(')')) return false;
    c = at;
    return true;
}

bool bad(string_view what, Failure& failure) {
    return failure.set(messages::bad_source("a controlled source", what));
}

constexpr std::size_t kCounted = kNoLimit; // `(n)` after the word tells the number of inputs

struct Function {
    string_view name;
    Form form;
    std::size_t inputs;
    bool all_letters; // false: HSPICE has it on E and G lines only
};
constexpr Function kFunctions[] = {
    {"poly", Form::Poly, kCounted, true},
    {"pwl", Form::Pwl, kCounted, true},
    {"npwl", Form::Pwl, kCounted, true},
    {"ppwl", Form::Pwl, kCounted, true},
    {"and", Form::Pwl, kCounted, true},
    {"nand", Form::Pwl, kCounted, true},
    {"or", Form::Pwl, kCounted, true},
    {"nor", Form::Pwl, kCounted, true},
    {"delay", Form::Delay, 1, true},
    {"vmrf", Form::Vmrf, 2, true},
    {"laplace", Form::Laplace, 1, false},
    {"pole", Form::Pole, 1, false},
    {"ztrans", Form::Ztrans, 1, false},
    {"freq", Form::Freq, 1, false},
    {"foster", Form::Foster, 1, false},
    {"opamp", Form::Opamp, 1, false},
    {"transformer", Form::Transformer, 1, false},
    {"noise", Form::Noise, 0, false},
};

// A function word with its `(n)`, if there is one, and how many inputs come after it
bool read_function(Cursor& c, ControlledSource& source, std::size_t& inputs, Failure& failure) {
    Cursor at = c;
    Span word;
    if (!read_after_sep(at, [&](Cursor& text) { return read_key(text, word); }) || eq_follows(at)) {
        return true;
    }
    const string_view text = text_at(c, word);
    // (the manual has it after `vcr`: decks `g_epwl`, `g_vcr_epwl`)
    if (equals_ignore_case(text, "epwl")) return bad("HSPICE rejects `epwl`", failure);
    const Function* known =
        std::find_if(std::begin(kFunctions), std::end(kFunctions), [&](const Function& function) {
            return equals_ignore_case(text, function.name);
        });
    if (known == std::end(kFunctions)) return true;
    if (known->form == Form::Noise && !key_follows(at)) return true; // a node with this name
    inputs = known->inputs;
    if (inputs == kCounted && !read_count(at, inputs)) {
        return bad("its function has no `(n)`, the number of its inputs", failure);
    }
    if (!known->all_letters && !source.by_nodes()) {
        return bad("only an E or a G line has this function", failure);
    }
    source.form = known->form;
    source.function = word;
    c = at;
    return true;
}

void read_keys(Cursor& c, std::vector<KeyValue>& params) { read_each(c, params, read_key_value); }

// The numbers, and the keys before and after them
void read_numbers(Cursor& c, ControlledSource& source) {
    const bool has_slash = source.form == Form::Laplace || source.form == Form::Pole ||
                           source.form == Form::Ztrans || source.form == Form::Foster;
    read_keys(c, source.params);
    for (;;) {
        Cursor at = c;
        Value value;
        bool separated = read_node_sep(at);
        if (has_slash && at.eat('/')) {
            if (source.denominator == 0) source.denominator = source.coeffs.size();
            read_node_sep(at); // optional
            separated = true;
        }
        if (!separated || !read_value(at, value) || eq_follows(at)) break;
        source.coeffs.push_back(value);
        c = at;
    }
    read_keys(c, source.params);
    read_trailing_delims(c); // optional
}

// What the numbers tell about the form, and whether they are enough for it
bool check_numbers(const Cursor& c, ControlledSource& source, Failure& failure) {
    const std::size_t count = source.coeffs.size();
    switch (source.form) {
    case Form::Linear:
        // (deck `e_level`; other lines have no `level`: deck `g_level`)
        for (const KeyValue& kv : source.params) {
            if (source.kind != 'E' || !equals_ignore_case(text_at(c, kv.key), "level")) continue;
            if (kv.value.is_number() && kv.value.as_number() == 1) source.form = Form::Opamp;
            if (kv.value.is_number() && kv.value.as_number() == 2) source.form = Form::Transformer;
        }
        if (source.form == Form::Opamp) return true;
        if (count == 0) return bad("it has no gain", failure);
        if (count > 1) source.form = Form::Poly; // (deck `e_coeffs_more`)
        return true;
    case Form::Poly: return count > 0 || bad("its `poly` has no coefficient", failure);
    case Form::Transformer: return count > 0 || bad("its transformer has no ratio", failure);
    case Form::Foster:
        source.denominator = 0; // (each `/` is a separator)
        return count > 0 || bad("its `foster` has no number", failure);
    case Form::Pwl:
        return (count > 0 && count % 2 == 0) ||
               bad("its table does not have two numbers for each point", failure);
    case Form::Freq:
        return (count >= 6 && count % 3 == 0) ||
               bad("its `freq` does not have two points or more of three numbers", failure);
    case Form::Laplace:
    case Form::Pole:
    case Form::Ztrans:
        return (source.denominator > 0 && source.denominator < count) ||
               bad("it does not have numbers before and after a `/` between blanks", failure);
    default: return true;
    }
}

} // namespace

bool read_controlled_source(Cursor& c, ControlledSource& source, Failure& failure) {
    if (!read_two_nodes(c, source.n1, source.n2, failure)) return false;
    read_element_keyword(c, source.keyword);
    std::size_t inputs = 1;
    if (!read_function(c, source, inputs, failure)) return false;
    if (!source.function.is_set() && key_follows(c)) {
        source.form = Form::Behavioral;
        inputs = 0;
    }
    for (std::size_t k = 0; k < inputs; ++k) {
        Span first, second;
        if (!read_node(c, first, failure)) return false;
        source.inputs.push_back(first);
        if (!source.by_nodes()) continue; // (E, G: two nodes for each input)
        if (!read_node(c, second, failure)) return false;
        source.inputs.push_back(second);
    }
    if (source.form == Form::Behavioral) {
        read_keys(c, source.params);
        return true;
    }
    read_numbers(c, source);
    return check_numbers(c, source, failure);
}

} // namespace spice
