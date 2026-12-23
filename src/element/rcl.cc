// R, C and L lines:
//     R1 a b 1k                  value
//     R1 a b 1k 0.1 0.2          value, tc1, tc2
//     R1 a b rmod 1k             model, then value
//     R1 a b rmod r=1k tc1=0.1   the value as the `r=` parameter
//     R1 a b 1k tc=0.1,0.2       tc1, tc2
//     C1 a b infinity            also c=infinity; not on an R line (deck `r_infinity`)
//     C1 a b POLY 1p 2p          the coefficients of a polynomial, not on an R line (`r_poly`)
// Which word is the model depends on the cards that the line can use, so the words are kept
// as written: src/elab/rcl_line.h gives them their places.
#include <limits>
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

struct RclForm {
    string_view key;     // `r`, `c` or `l`
    string_view element; // names the element in an error: `a resistor`
};

constexpr RclForm kResistor = {"r", "a resistor"};
constexpr RclForm kCapacitor = {"c", "a capacitor"};
constexpr RclForm kInductor = {"l", "an inductor"};

// A word that is not a key (`r` in `r=1k`). A word that goes on where the
// expression ends (`rmod#1`) can only be the name of a card.
bool read_bare_word(Cursor& c, Value& word) {
    Cursor at = c;
    if (at.starts_with('*') || !read_value(at, word) || eq_follows(at)) return false;
    if (word.is_expr() && !word.quoted()) {
        Cursor after_name = c;
        Span name;
        if (read_name(after_name, name) && after_name.offset > at.offset) {
            word = Value::expr(name);
            at = after_name;
        }
    }
    c = at;
    return true;
}

// `poly` and its coefficients, which are items `poly` of `params`. A coefficient is needed
// (deck `l_poly_none`), and no key comes before them (`l_poly_keyed`).
bool read_poly(Cursor& c, std::vector<KeyValue>& params) {
    Cursor at = c;
    KeyValue item;
    if (!read_after_sep(at, [&](Cursor& text) { return read_key(text, item.key); }) ||
        !equals_ignore_case(text_at(c, item.key), "poly")) {
        return false;
    }
    while (read_node_sep(at) && read_value(at, item.value) && !eq_follows(at)) {
        params.push_back(item);
        c = at;
    }
    read_trailing_delims(c); // optional
    return !params.empty();
}

// `infinity` is a number on a C and an L line
Value value_of(const Cursor& c, const RclForm& form, const Value& word) {
    const bool is_infinity = form.key != "r" && !word.quoted() &&
                             equals_ignore_case(text_at(c, word.text()), "infinity");
    return is_infinity ? Value::number(std::numeric_limits<double>::infinity(), word.text())
                       : word;
}

bool read_rcl(Cursor& c, const RclForm& form, Passive& out, Failure& failure) {
    if (!read_two_nodes(c, out.n1, out.n2, failure)) return false;
    Value word;
    auto read_word = [&](Cursor& at) {
        if (!read_bare_word(at, word)) return false;
        word = value_of(at, form, word);
        return true;
    };
    if (form.key != "r" && read_poly(c, out.params)) {
        // no word is left
    } else if (read_after_sep(c, read_word)) {
        out.word = word;
        while (read_after_sep(c, read_word)) out.more_words.push_back(word);
    }
    const auto read_tc = [&](Cursor& at) { return read_list(at, {"tc", 2}, out.params); };
    KeyValue kv;
    for (;;) {
        if (read_after_sep(c, read_tc)) continue;
        if (!read_after_sep(c, [&](Cursor& at) { return read_name_value(at, kv); })) break;
        if (equals_ignore_case(text_at(c, kv.key), form.key)) {
            out.key = value_of(c, form, kv.value);
        } else {
            out.params.push_back(kv);
        }
    }
    if (out.word.is_set() || out.key.is_set() || !out.params.empty()) return true;
    return no_value(c, form.element, form.key, failure);
}

} // namespace

bool read_resistor(Cursor& c, Passive& r, Failure& failure) {
    return read_rcl(c, kResistor, r, failure);
}

bool read_capacitor(Cursor& c, Passive& cap, Failure& failure) {
    return read_rcl(c, kCapacitor, cap, failure);
}

bool read_inductor(Cursor& c, Passive& l, Failure& failure) {
    return read_rcl(c, kInductor, l, failure);
}

} // namespace spice
