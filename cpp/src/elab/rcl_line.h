// An R, C or L line as HSPICE reads it: which word is the value, which
// the model, and which the temperature coefficients.
//
// The parser cannot tell: a word after the nodes is a model only when a
// `.model` card of that name is visible from the line, and that depends on
// the hierarchy. The rules, each measured on HSPICE P-2019.06 (see
// golden/NOTES.md, "Elements: R, C and L"):
//
//     R1 a b rmod 2k          with a card `rmod`: the model, then the value
//     R1 a b rmod r=3k        with a card `rmod`: the model, and the value
//     R1 a b rmod             with a card `rmod`: the model alone
//     R1 a b rval 0.004       without a card `rval`: the value, then TC1
//     R1 a b rval r=5k        without a card `rval`: the value is `rval`
//     R1 a b 'rval*1' r=5k    an expression in quotes wins over `r=`
//     R1 a b 1k 0.004 r=5k    a number does not: 5k, and TC1
//     L1 a b 1n lmod          an inductor has its model after its value too
#pragma once

#include <cstddef>
#include <functional>
#include <string_view>

#include "spice/eval.h"
#include "spice/netlist.h"

namespace spice {

struct RclReading {
    std::string_view model; // empty: no model
    bool has_value = false;
    ValueRef value;
    // TC1 and TC2, when the line gives them by place
    ValueRef tc[2];
    std::size_t tcs = 0;
};

// How HSPICE reads `line`, an R, C or L line. `is_card` tells whether a
// name is a model card that the line can use.
RclReading read_rcl_line(const ElementLine& line,
                         const std::function<bool(std::string_view)>& is_card);

} // namespace spice
