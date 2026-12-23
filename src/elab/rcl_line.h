// An R, C or L line as HSPICE reads it: which word is the value, the model,
// and the temperature coefficients. The parser cannot tell: a word is a model
// when a card of that name is visible from the line. Measured on HSPICE
// (golden/NOTES.md, "Elements: R, C and L"):
//
//     R1 a b rmod 2k          with a card `rmod`: the model, then the value
//     R1 a b rmod r=3k        with a card `rmod`: the model, and the value
//     R1 a b rmod             with a card `rmod`: the model alone
//     R1 a b rval 0.004       without a card `rval`: the value, then TC1
//     R1 a b rval r=5k        without a card `rval`: the value is `rval`
//     R1 a b 'rval*1' r=5k    an expression in quotes wins over `r=`
//     R1 a b 1k 0.004 r=5k    a number does not: 5k, and TC1
//     L1 a b 1n lmod          an inductor has its model after its value too
//     R1 a b rval rmod        a value, then a card: HSPICE rejects the line
//                             (golden `res_value_model`, `res_name_model`)
//     C1 a b cval cmod        a value, then a card: HSPICE does not read the
//                             value and uses 0 (`cap_value_model`, `cap_name_model`)
//
// A word that is no card and no parameter either (`R1 a b rppoly w=1u`, in a
// deck without its PDK) is read as a model whose card is missing. HSPICE rejects
// such a line (golden `unquoted_space`), so this changes no line that it runs.
#pragma once

#include <cstddef>
#include <string_view>

#include "elab/card_finder.h"
#include "spice/netlist.h"

namespace spice {

// The values as the parser keeps them (Value::text tells where each is written).
struct RclReading {
    std::string_view model; // empty: no model
    // `model` is a word that is no card and no parameter
    bool model_undefined = false;
    Value value;            // not set: no value
    Value tc[2];            // TC1 and TC2, when the line gives them by place
    std::size_t tcs = 0;
    // R, C: a value, then the name of a card (`model`); `value` is the word
    // that HSPICE does not read as the value
    bool model_after_value = false;
    // A word after TC2, which has no place (not set when none)
    Span unplaced = Span::none();
};

// Of `line` at the end of `path`, whose cards `cards` finds.
RclReading read_rcl_line(const ElementLine& line, const InstancePath& path, CardFinder& cards);

} // namespace spice
