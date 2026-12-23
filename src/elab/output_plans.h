// The plans of the output lines and of the measures of a deck, for the circuit and for the
// queries.
#pragma once

#include <string>
#include <vector>

#include "spice/circuit.h"
#include "spice/levels.h"
#include "spice/netlist.h"
#include "spice/output_plan.h"

namespace spice {

// What is wrong with an output line or a measure
struct OutputProblem {
    enum class Kind {
        Warning,     // HSPICE leaves the line or a part of it out, or reads it in its own way
        UnknownName, // the same, for a node, an element or a parameter that nothing read has
        Rejected,    // HSPICE stops
        BadText,     // the same, for a value that has an error in the parse
    };
    const RunLine* line = nullptr;
    Kind kind = Kind::Warning;
    std::string message; // with the text of the line

    bool is_error() const { return kind != Kind::Warning && kind != Kind::UnknownName; }
};

// In netlist order. A plan has what HSPICE finds of its line; a line with nothing left has none.
struct OutputPlans {
    std::vector<OutputPlan> outputs;
    std::vector<MeasurePlan> measures;
    std::vector<OutputProblem> problems;
};

// Of the first run; `top` is the top level of `netlist`. `circuit` has the names that the lines
// can read: without the cell of the top level (ElabOptions::subckt) there are no plans.
OutputPlans output_plans(const Netlist& netlist, const TopLevel& top, const Circuit& circuit);

} // namespace spice
