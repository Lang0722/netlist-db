// What the output lines (`.print`, `.probe`, `.plot`, `.graph`) and the measures of a deck
// read, with their numbers computed.
//
//     .param vdd=2
//     .tran 1n 20n
//     .print v(a) y=par('v(a)*vdd')
//     .meas delay trig v(a) val='vdd/2' rise=1 targ v(b) val='vdd/2' fall=last
//
//     outputs[0]   print, tran:  v(a)   y, the expression `v(a)*2`
//     measures[0]  delay, tran:  trig, v(a)  val 1, rise 1
//                                targ, v(b)  val 1, fall -1 (the last one)
//
// A node and an element are a name, `x1.n`, as the line writes it. The names and the lines are
// views of the deck: the Deck and the Netlist must outlive them. Rules measured on HSPICE:
// golden/NOTES.md, "Outputs and measures".
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "spice/netlist.h"

namespace spice {

// What an output line prints, or what a measure reads
struct PlanVariable {
    std::string_view label;              // the `y` of `y=v(a)`
    // `v`, `lx7`, `par`; empty for `'v(a)*vdd'` alone. It is not checked that HSPICE has it.
    std::string_view function;
    std::vector<std::string_view> names; // the nodes `a` and `b` of `v(a,b)`, or an element
    // The expression, when it is one, with every parameter as a number: `v(a)*2`. It can read
    // the label of another output, and the result of a measure.
    std::string expression;

    std::string text() const; // `v(a,b)`, `y=par('v(a)*2')`
};

struct OutputPlan {
    const RunLine* line = nullptr; // it has the Output
    std::string command;           // `print`, `probe`, `plot` or `graph`
    std::string analysis;          // the one whose results it prints, in lower case: `tran`
    std::vector<PlanVariable> variables;
};

// `val='vdd/2'`
struct MeasureNumber {
    std::string name; // in lower case; `val` for the 0.5 of `v(a)=0.5`
    // -1 for `rise=last`, -2 for the edge before it, and 1 for `reverse`, which has none
    double value = 0;
    // Not empty: only the simulation has the number, as of a result of another measure
    // (`m1*1.1`), of voltages (`v(b)/2`), or of `td=trig`, which is `trig` here
    std::string expression;
};

struct MeasurePlan {
    struct Part {
        MeasurePart::Kind kind = MeasurePart::Kind::Trig;
        std::vector<PlanVariable> variables;
        // Each name once. Param: the equation is the number `param`.
        std::vector<MeasureNumber> numbers;
    };

    const RunLine* line = nullptr; // it has the Measure
    std::string analysis;          // as of an OutputPlan
    bool is_continuous = false;    // `tran_cont`: a result for each event, not for one
    std::string_view result;
    std::vector<Part> parts;
};

// `trig`, `targ`, `find`, ...
const char* kind_name(MeasurePart::Kind kind);

} // namespace spice
