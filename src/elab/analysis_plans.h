// The plans of the analysis lines of a deck, for the circuit and for the queries.
#pragma once

#include <string>
#include <vector>

#include "spice/analysis_plan.h"
#include "spice/levels.h"
#include "spice/netlist.h"

namespace spice {

// What is wrong with an analysis line
struct AnalysisProblem {
    enum class Kind {
        Warning,     // HSPICE reads the line in a way of its own
        Rejected,    // HSPICE stops
        UnknownName, // the same, for a parameter that no statement read defines
        BadText,     // the same, for a value that has an error in the parse
    };
    const Item<Analysis>* line = nullptr;
    Kind kind = Kind::Rejected;
    std::string message; // with the text of the line
};

struct AnalysisPlans {
    std::vector<double> temperatures; // one at least; the first one is `temper`
    std::vector<AnalysisPlan> plans;  // in netlist order, without the lines with an error
    std::vector<AnalysisProblem> problems;
};

// Of the first run; `top` is the top level of `netlist`.
AnalysisPlans analysis_plans(const Netlist& netlist, const TopLevel& top);

} // namespace spice
