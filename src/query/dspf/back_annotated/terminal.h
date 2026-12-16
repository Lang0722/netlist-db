// The terminal that a DSPF pin name names, by the default `BA_TERMINAL` rule
// of the HSPICE User Guide (golden/NOTES.md, "Hierarchical DSPF names"): the
// first letter of the name, in any case. A number `n` is the terminal `n`
// (assumed). HSPICE does not check pin names (kit `dspf_hier`,
// `hier_pin_unknown`), so this only feeds diagnostic `dspf_pin_unknown`.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include "query/model.h"

namespace spice::query::dspf {

// `terminal` from 0. False when the pin names none of the `pins` terminals.
bool terminal_of(ElemKind kind, char letter, std::size_t pins, std::string_view pin,
                 std::size_t& terminal);

// For a message: `D, G, S, B`
std::string terminal_names(ElemKind kind, char letter);

} // namespace spice::query::dspf
