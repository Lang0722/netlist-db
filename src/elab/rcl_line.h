// An R, C or L line as HSPICE reads it: which word is the model, the value and the
// numbers after it. The parser cannot tell: a word is a model when a card of that
// name is visible from the line, also `k-1`, which reads as an expression too.
// Measured on HSPICE (docs/HSPICE.md, "Elements: R, C and L"):
//
//     R1 a b rmod 2k          with a card `rmod`: the model, then the value
//     R1 a b rmod r=3k        with a card `rmod`: the model, and the value
//     R1 a b rmod             with a card `rmod`: the model alone
//     R1 a b rval 0.004       without a card `rval`: the value, then TC1
//     R1 a b rval r=5k        without a card `rval`: the value is `rval`
//     R1 a b 'rval*1' r=5k    an expression in quotes wins over `r=`
//     R1 a b 1k 0.004 r=5k    a number does not: 5k, and TC1
//     R1 a b 1k 0.1 0.2 3 2   TC1, TC2, the scale and M (`rcl_places`)
//     L1 a b 1n lmod          an inductor has its model after its value too
//     R1 a b rval rmod        a value, then a card: HSPICE rejects the line
//                             (decks `res_value_model`, `res_name_model`)
//     L1 a b poly 1n 2n l=5n  the first coefficient is the value (`l_poly_key`)
//     C1 a b cval cmod        a value, then a card: HSPICE does not read the
//                             value and uses 0 (`cap_value_model`, `cap_name_model`)
//
// A word that is no card and no parameter either (`R1 a b rppoly w=1u`, in a deck
// without its PDK) is read as a model whose card is missing. HSPICE rejects such a
// line (deck `unquoted_space`), so this changes no line that it runs.
#pragma once

#include <cstddef>
#include <string_view>

#include "elab/card_finder.h"
#include "spice/netlist.h"

namespace spice {

// What the words after the value are
struct RclPlaces {
    std::size_t count;
    std::string_view names[5];
};
const RclPlaces& rcl_places(RecordKind kind);

// The values as the parser keeps them (Value::text tells where each is written).
struct RclReading {
    std::string_view model; // empty: no model
    // `model` is a word that is no card and no parameter
    bool model_undefined = false;
    Value value;            // not set: no value
    // The words after the value: from `first_number` in Passive::more_words.
    // One past the last place changes nothing (`r_five_numbers`).
    std::size_t first_number = 0;
    // R, C: a value, then the name of a card (`model`); `value` is the word
    // that HSPICE does not read as the value
    bool model_after_value = false;
};

// Of `line` at the end of `path`, whose cards `cards` finds.
RclReading read_rcl_line(const ElementLine& line, const InstancePath& path, CardFinder& cards);

} // namespace spice
