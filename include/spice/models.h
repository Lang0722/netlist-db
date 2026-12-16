// Which model HSPICE uses for each MOSFET of a netlist.
//
//     spice::Netlist netlist = spice::build_netlist(deck);
//     spice::for_each_mosfet_model(netlist, "", [](const spice::MosfetRow& row) { ... });
//
// A MOSFET line names a model. HSPICE uses the model of that very name, or,
// in a binned library, the bin `name.N` whose ranges (LMIN, LMAX, WMIN,
// WMAX) hold the length and the width of the transistor. Both are looked
// up from the level of the line up to the top level. The length and the
// width come from the line, with the parameters of every subckt instance
// above it.
//
// This part follows the rules measured on HSPICE P-2019.06 for the lines it
// reads. It will be reworked when the simulator behind this front end
// exists: keep its users few.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "spice/eval.h"
#include "spice/netlist.h"

namespace spice {

// How deep a hierarchy of subckt instances is followed
constexpr std::size_t kMaxHierarchyDepth = 256;

// Why no model could be chosen for a MOSFET, or why a line that holds
// MOSFETs could not be followed
struct SelectError {
    enum class Kind {
        NoModel,        // no model of this name, and no bins `name.N`
        NoBin,          // bins `name.N` exist, but none holds this size
        MissingLimits,  // a bin of the name does not set its limits
        Eval,           // a value (L, W, a limit of a bin) could not be computed
        TooManyNodes,   // more than 7 nodes before the model name
        DigitFifthWord, // a word that starts with a digit in the place of the model name
        BadSize,        // L or M not positive, W or NF negative
        // The kinds below do not concern one MOSFET, but a line that holds
        // an unknown number of them (see `is_mosfet`).
        NoSubckt,  // an X line with no definition of its subckt
        NodeCount, // an X line whose node count is not that of the subckt
        Recursive, // an X line inside the definition that it calls
        TooDeep,   // an X line below kMaxHierarchyDepth levels
        Condition, // an `.if` condition that could not be computed
    };
    Kind kind = Kind::NoModel;
    // The model or the subckt. Eval, BadSize: what could not be computed
    // (`L`, `LMIN of model nch.1`). Condition: the condition.
    std::string name;
    std::string word;      // DigitFifthWord: the word
    double l = 0;          // NoBin
    double w = 0;          // NoBin
    double value = 0;      // BadSize
    std::size_t count = 0; // NoBin: the bins. TooManyNodes, NodeCount: the nodes
    std::size_t ports = 0; // NodeCount: the ports of the subckt
    EvalError error;       // Eval, Condition

    // Whether this error stands for one MOSFET
    bool is_mosfet() const;
    // One sentence for a person
    std::string message() const;
};

// The model chosen for a MOSFET
struct Selection {
    const Item<Model>* model = nullptr;
    // The level that defines it: its place in the instance path of the
    // MOSFET (0: the top level). Its parameters are computed there.
    std::size_t level = 0;
    // The length and the width it was chosen for (after `.option scale`)
    double l = 0;
    double w = 0;
    double nf = 1; // the number of fingers (`NF`, 1 if not given)

    std::string_view model_name() const { return model->text((*model)->name); }
};

// A MOSFET of the circuit with the model chosen for it; or a line that
// hides MOSFETs, with its error (see SelectError::is_mosfet)
struct MosfetRow {
    // The path of the instance: the subckt instances above it, then its own
    // name (`Xinv.Mn`). The row of an `.if` block is named `if`.
    std::string path;
    // The model name on the line; for an X line, the subckt name
    std::string_view model_name;
    bool ok = false;
    Selection selection; // when `ok`
    SelectError error;   // when not `ok`
};

// Calls `row` with each MOSFET of the circuit, in netlist order: those of
// the top level and of the subckt instances under it. With `subckt` not
// empty: those of an instance of that subckt (of the top level) with its
// default parameters; false when there is no such subckt.
//
// `far_reads`, when not null, gets the reads where HSPICE can use another
// value (see FarRead).
bool for_each_mosfet_model(const Netlist& netlist, std::string_view subckt,
                           const std::function<void(const MosfetRow&)>& row,
                           std::vector<FarRead>* far_reads = nullptr);

// How many MOSFETs of a circuit use each model
struct ModelUsage {
    struct Use {
        const Item<Model>* model = nullptr;
        std::uint64_t mosfets = 0;
    };
    struct Failure {
        SelectError error;
        std::uint64_t count = 0; // the MOSFETs, or the lines that hide some
        std::string path;        // the path of the first one
    };
    std::uint64_t mosfets = 0; // too low when a line hides MOSFETs
    std::vector<Use> models;      // the most used first
    std::vector<Failure> errors;  // the most frequent first
    std::vector<FarRead> far_reads;
};

// Counts the rows of `for_each_mosfet_model`, without reading every
// instance: one whose counts follow from an instance read before takes
// them from it (src/models/usage.cc). So the time grows with the size of
// the netlist, not with the number of transistors of the hierarchy.
bool model_usage(const Netlist& netlist, std::string_view subckt, ModelUsage& usage);

// Whether the netlist only defines things: no element line at the top
// level, also in no branch of an `.if` block
bool is_library(const Level& top);

} // namespace spice
