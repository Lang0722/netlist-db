// The facts of the hierarchy of a netlist, from the cell walk (hier/cells.h): the
// copies of each definition, the definitions that each X line binds to,
// the devices, the problems of the walk and the values that HSPICE rejects.
// Definitions that no instance path from the root reaches are walked too,
// each from where it is written (HierarchyWalk::run), so that their X lines
// have bindings.
#pragma once

#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

#include "elab/value_checks.h"
#include "spice/count.h"
#include "spice/models.h"
#include "spice/netlist.h"

namespace spice {

struct HierFacts {
    struct Definition {
        const SubcktDef* def = nullptr;
        // Its instances in the hierarchy expanded from the root (the `m` of an
        // X line is not multiplied in); 0 when no instance path from the root
        // reaches it.
        Count copies = 0;
        // False below an X line that the walk refuses (Recursive, TooDeep)
        // on a path from the root: it and the definitions it leads to.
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
        std::vector<Binding> bindings;    // in the order met
    };
    // Devices: element lines that are not X lines.
    struct Devices {
        RecordKind kind = RecordKind::OtherElement;
        char letter = 0; // the first of the name, in lower case
        Count count = 0;
    };
    struct Problem {
        // An X line (Recursive, TooDeep, NodeCount); null: an `.if` condition
        // that cannot be computed (Condition).
        const ElementLine* line = nullptr;
        const SubcktDef* owner = nullptr;    // the level where it was met; null: the top level
        const SubcktDef* binds_to = nullptr; // of the X line
        SelectError error;
        Count count = 0;  // the instances that met it
        std::string path; // where it was met first: `x1.x2.xbad`, `x1.x2.if`
    };
    // A line with a value that HSPICE rejects (value_checks.h).
    struct Rejected {
        const ElementLine* line = nullptr;
        const SubcktDef* owner = nullptr; // where it is written; null: the top level
        RejectedValue what;
        Count count = 0; // the instances that read it
    };

    // The lines of one definition that name one model with no card that they can use
    struct MissingModel {
        MissingCard what;
        const ElementLine* line = nullptr; // the first of them
        const SubcktDef* owner = nullptr;  // where they are written; null: the top level
        std::size_t lines = 0;
        bool reached = false; // on a path from the root
    };

    const SubcktDef* root = nullptr; // null: the top level
    // In the order of `all_definitions` (roots.h).
    std::vector<Definition> definitions;
    // Every X line read by a walk, in the order met. A line written in a
    // definition the root reaches has the bindings met on the paths from
    // the root, any other those met in the walks of the definitions the
    // root does not reach.
    std::vector<XLine> x_lines;
    // On the paths from the root, by kind and letter.
    std::vector<Devices> devices;
    // The subckt instances in all (the root, when it is a subckt, included).
    Count instances = 0;
    // On the paths from the root, in the order met.
    std::vector<Problem> problems;
    // On the paths from the root, in the order met.
    std::vector<Rejected> rejected;
    // Whatever the root: HSPICE evaluates all the top-level parameters.
    std::vector<UndefinedTopParam> undefined_top_params;
    // Of the top-level parameters, and of what is read on the paths from the root
    std::vector<StatisticalCall> statistical_calls;
    // Met in the walks of the definitions the root does not reach, in lines
    // written there.
    std::vector<Problem> unreached_problems;
    // One entry for each name in each definition, also in one that the root does
    // not reach: a deck without its PDK has thousands of such lines.
    std::vector<MissingModel> missing_models;

    // Null for a definition of a later `.alter` run.
    const Definition* definition(const SubcktDef* def) const;
    // Null for a line that no walk read.
    const XLine* x_line(const ElementLine* line) const;

    std::unordered_map<const SubcktDef*, std::size_t> definition_index;
    std::unordered_map<const ElementLine*, std::size_t> x_line_index;
};

// The facts of the hierarchy from `root` (null: the top level).
HierFacts hierarchy_facts(const Netlist& netlist, const SubcktDef* root);

} // namespace spice
