// The way in: netlist files, read to the circuit that they describe.
//
//     const spice::Design design({"top.sp"});
//     design.circuit.for_each_instance([](const spice::Instance& x) { ... });
//
// Each stage holds views of the one before it: the netlist of the deck, the circuit of both. A
// Design keeps the three together, in one place. Who needs one stage alone calls `parse_deck`
// (parser.h), `build_netlist` (netlist.h) or `elaborate` (circuit.h).
#pragma once

#include <string>
#include <vector>

#include "spice/circuit.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "spice/tree.h"

namespace spice {

struct Design {
    // Nothing fails as a whole: what is wrong is in `netlist.diagnostics` and
    // `circuit.problems`
    explicit Design(const std::vector<std::string>& paths,
                    const ParseOptions& parse_options = ParseOptions(),
                    const ElabOptions& elab_options = ElabOptions());
    Design(const Design&) = delete;
    Design& operator=(const Design&) = delete;

    const Deck deck;       // the text and the parse tree of each file
    const Netlist netlist; // one netlist of them, with the includes in their places
    Circuit circuit;       // its cells and devices, with their values computed
    // False: `ElabOptions::subckt` names no subckt of the top level, and `circuit` is empty
    const bool has_circuit;
};

} // namespace spice
