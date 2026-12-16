// The terminal of a device that a DSPF pin name names: the default rule
// of `.option BA_TERMINAL` of HSPICE (HSPICE User Guide B-2008.09,
// "Post-Layout Back-Annotation"). P-2019.06 does not check a pin name
// against it: a `*|I` record whose pin names no terminal of a resistor
// (`RA:Q`) is expanded with no message (kit `scripts/hspice_kit/dspf_hier`,
// `hier_pin_unknown`). So the rule only reports how a file fits the
// netlist (diagnostic `dspf_pin_unknown`).
//
// The rule reads the first letter of the pin name, in any letter case:
// for M and J elements `D`, `G`, `S`, `B` are the terminals 1 to 4; for Q
// elements `C`, `B`, `E`, `S`; for R, C and D elements `A` or `P` is the
// terminal 1, `M`, `B`, `C` or `N` the terminal 2, and `S` the terminal 3.
// A pin name that is a number `n` (from 1) is the terminal `n` of any
// element (an assumed variant: the guide does not list it).
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include "query/model.h"

namespace spice::query::dspf {

// Sets `terminal` to the terminal (from 0) that the pin name `pin` names
// of an element of type `kind` (`letter`: `Element::letter`) with `pins`
// nodes. False when it names none that the element has.
bool terminal_of(ElemKind kind, char letter, std::size_t pins, std::string_view pin,
                 std::size_t& terminal);

// The default terminal names of the type, for a message (`D, G, S, B`)
std::string terminal_names(ElemKind kind, char letter);

} // namespace spice::query::dspf
