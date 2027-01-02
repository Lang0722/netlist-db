// What a line of a circuit stands for (signal::DeviceKind) in the words of the answers, and what
// its pins do on their nets.
#pragma once

#include <cstddef>
#include <string_view>

#include "signal/kinds.h"

namespace spice::view {

using signal::DeviceKind;

// `nmos` (also a MOSFET whose type nothing tells), `pmos`, `npn`, `resistor`, `vsource`, ..., and
// for what has no such word the letter of its line: `e`, `k`, `t`. An X line that stands for no
// device is "", or `instance` when the netlist does not have its cell. `line`: the name of the line
std::string_view word_of(const DeviceKind& kind, std::string_view line);
// What a designer calls it: `NMOS transistor`, `voltage source`, `block`; `element` when it has no
// other name
std::string_view words_for(std::string_view kind);

// The same as DeviceKind::is_mosfet and DeviceKind::is_block, of such a word
inline bool is_transistor(std::string_view kind) { return kind == "nmos" || kind == "pmos"; }
inline bool is_block(std::string_view kind) { return kind.empty() || kind == "instance"; }

// What a pin does on its net: `Drives` can give it a voltage (drain, source, emitter, a source),
// `Gates` only listen (a gate, a base, the control of an E or G line)
enum End : std::size_t { Drives, Gates, Passives, Bulks, Unknowns, kEnds };
End end_of(const DeviceKind& kind, std::size_t pin);

} // namespace spice::view
