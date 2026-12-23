// What an analysis line runs, with its numbers computed.
//
//     .param vdd=2
//     .dc v1 0 vdd 0.5 sweep temp 25 125 50
//
//     loops[0]  the source v1, 5 points: 0 0.5 1 1.5 2     (the inner loop)
//     loops[1]  the temperature, 3 points: 25 75 125
//
// A point of a loop is computed when it is asked for, so a long sweep takes no memory.
// The names and the lines are views of the deck: the Deck and the Netlist must outlive
// them. Rules measured on HSPICE: golden/NOTES.md, "Analysis lines".
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "spice/count.h"
#include "spice/levels.h"
#include "spice/netlist.h"

namespace spice {

// What the values of a loop change
struct LoopVariable {
    enum class Kind : std::uint8_t {
        Parameter,   // `name`, a parameter of the top level
        Source,      // the DC value of a V or an I line
        Temperature, // of the circuit; of a `.data` block, the parameter `name` too
        Frequency,   // of an `.ac`
        Time,        // of a `.tran data=`: the results are at these times
        Run,         // the number of a Monte Carlo run: run 1 has the nominal values
    };
    Kind kind = Kind::Parameter;
    std::string_view name;               // as written; empty where the line has none
    const ElementLine* source = nullptr; // Source: its line
    std::string instance;                // Source: the instance it is in, `X1.X2`; empty: the
                                         // top level

    std::string source_path() const; // Source: `X1.X2.V1`
};

// One loop of an analysis
struct Loop {
    const Sweep* line = nullptr;
    const Item<Data>* block = nullptr; // `data=`: the block with its rows
    // One; for `data=` one for each column of the block; for `optimize=` none
    std::vector<LoopVariable> variables;
    // 0 where the netlist does not say it: for `optimize=`, and for a `.data` block whose
    // rows are in files
    Count points = 0;

    // The value of `variables[variable]` at a point, from 0 on
    double value(Count point, std::size_t variable = 0) const;
    // Gives `values` what the loop changes in the circuit at a point: parameters and the
    // temperature (see ElabOptions::point). The value of a source, a frequency, a time and the
    // number of a run change no other value of the circuit.
    void set(Count point, SweepPoint& values) const;

    // What `value` reads. The rows of `data=`, `poi` and `monte=list(...)`, one after the other:
    std::vector<double> rows;
    // Without rows, the value is `first + step * point`. With a `base` (10 for `dec`, 2 for
    // `oct`) it is `first * base^(point / per_base)`. The last point is `last`.
    double first = 0;
    double last = 0;
    double step = 0;
    double base = 0;
    double per_base = 0; // points for each decade or octave
};

// One `.op`, `.dc`, `.ac` or `.tran`
struct AnalysisPlan {
    struct Interval {
        double step = 0;
        double stop = 0;
    };

    const Item<Analysis>* line = nullptr; // it has the kind and `uic`
    // The first one is the inner loop. Ac: the first one has the frequencies. Its numbers can
    // read what the next one changes: the circuit at a point of that loop has them there.
    std::vector<Loop> loops;
    // Tran without `data=`: the results are at 0, then each time one `step` later (that of the
    // interval that the time is in), and at the last `stop`. Those before `start` are left out.
    std::vector<Interval> intervals;
    double start = 0;
    std::vector<double> times; // Op: those of the operating points after the one at 0
};

// `parameter`, `source`, `temperature`, `frequency`, `time`, `run`
const char* kind_name(LoopVariable::Kind kind);
// `step`, `lin`, `dec`, `oct`, `poi`, `data`, `monte`, `list`, `optimize`
const char* kind_name(Sweep::Kind kind);

} // namespace spice
