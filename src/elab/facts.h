// What the queries ask of the hierarchy of a netlist, read from its circuit
// (spice/circuit.h): the copies of each definition, the definitions that each X
// line binds to, and the devices by kind.
#pragma once

#include <cstddef>
#include <unordered_map>
#include <vector>

#include "spice/circuit.h"
#include "spice/count.h"
#include "spice/netlist.h"

namespace spice {

struct HierFacts {
    struct Definition {
        const SubcktDef* def = nullptr;
        // Its instances in the hierarchy expanded from the root (the `m` of an
        // X line is not multiplied in); 0 when no instance path from the root
        // reaches it.
        Count copies = 0;
        // False where the elaboration stops on a path from the root: below an X
        // line in an instance of the subckt that it calls or too many levels
        // down (the definitions that the line leads to), and at the limit of
        // the lines (all of them).
        bool copies_known = true;
    };
    struct Binding {
        const SubcktDef* def = nullptr; // null: no definition is visible
        // The instances of its level that read the line with this binding,
        // on the paths from the root (each makes an instance unless a problem
        // stops it); 0 when no path from the root reaches the line.
        Count count = 0;
    };
    struct XLine {
        const ElementLine* line = nullptr;
        const SubcktDef* owner = nullptr; // where it is written; null: the top level
        std::vector<Binding> bindings;
    };
    // Devices: element lines that are not X lines.
    struct Devices {
        RecordKind kind = RecordKind::OtherElement;
        char letter = 0; // the first of the name, in lower case
        Count count = 0;
    };

    // In the order of `all_definitions` (roots.h).
    std::vector<Definition> definitions;
    // A line written in a definition that the root reaches has the bindings met
    // on the paths from the root, any other those met where it is written.
    std::vector<XLine> x_lines;
    // On the paths from the root, by kind and letter.
    std::vector<Devices> devices;
    // The subckt instances in all (the root, when it is a subckt, included).
    Count instances = 0;

    // Null for a definition of a later `.alter` run.
    const Definition* definition(const SubcktDef* def) const;
    // Null for a line that no instance reads (in an `.if` branch).
    const XLine* x_line(const ElementLine* line) const;

    std::unordered_map<const SubcktDef*, std::size_t> definition_index;
    std::unordered_map<const ElementLine*, std::size_t> x_line_index;
};

// `circuit` is that of `netlist`, with ElabOptions::unreached.
HierFacts hierarchy_facts(const Netlist& netlist, const Circuit& circuit);

} // namespace spice
