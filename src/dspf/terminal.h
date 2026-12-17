// The terminal that a DSPF pin name names, by the default `BA_TERMINAL` rule
// of the HSPICE User Guide (golden/NOTES.md, "Hierarchical DSPF names"): the
// first letter of the name, in any case. A number `n` is the terminal `n`
// (assumed). HSPICE does not check pin names (kit `dspf_hier`,
// `hier_pin_unknown`), so this only tells how a file fits the netlist.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include "spice/tree.h"

namespace spice::dspf {

// `letter`: the first letter of the element name, in lower case (an
// OtherElement `j` is a JFET). `terminal` from 0. False when the pin names
// none of the `pins` terminals.
bool terminal_of(RecordKind kind, char letter, std::size_t pins, std::string_view pin,
                 std::size_t& terminal);

// A terminal number: digits after at most one `+`
bool terminal_number(std::string_view pin, std::size_t& number);

// For a message: `D, G, S, B`
std::string terminal_names(RecordKind kind, char letter);

} // namespace spice::dspf
