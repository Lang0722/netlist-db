// Which model HSPICE uses for each MOSFET of a netlist: the model of that
// name, or the bin `name.N` whose LMIN..LMAX and WMIN..WMAX hold the
// transistor's L and W, looked up from the line's level to the top. To be
// reworked once a simulator exists: keep its users few.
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
        // About a line that holds an unknown number of MOSFETs (`is_mosfet`)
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
    double bin_w = 0;      // NoBin: the W the bins compare (W/NF for one finger)
    double value = 0;      // BadSize
    std::size_t count = 0; // NoBin: the bins. TooManyNodes, NodeCount: the nodes
    std::size_t ports = 0; // NodeCount: the ports of the subckt
    EvalError error;       // Eval, Condition
    const IfBlock* block = nullptr; // Condition

    // Whether this error stands for one MOSFET
    bool is_mosfet() const;
    std::string message() const;
};

struct Selection {
    const Item<Model>* model = nullptr;
    // The level that defines it, as a depth in the MOSFET's instance path
    // (0: the top level); its parameters are computed there
    std::size_t level = 0;
    // The length and width it was chosen for (after `.option scale`)
    double l = 0;
    double w = 0;
    double nf = 1; // the number of fingers (`NF`, 1 if not given)
    bool binned = false; // the model is a bin `name.N`
    // The bins of the name looked at before the model, none of which holds
    // the MOSFET: those of the levels below the model's, then those before
    // it at its level
    std::size_t bins_passed = 0;

    std::string_view model_name() const { return model->text((*model)->name); }
};

// A MOSFET of the circuit with the model chosen for it; or a line that
// hides MOSFETs, with its error (see SelectError::is_mosfet)
struct MosfetRow {
    // `Xinv.Mn`; `if` for the row of an `.if` block
    std::string path;
    // The model name on the line; for an X line, the subckt name
    std::string_view model_name;
    bool ok = false;
    Selection selection; // when `ok`
    SelectError error;   // when not `ok`
};

// Calls `row` with each MOSFET of the circuit in netlist order. With `subckt`
// not empty: those of one instance of that top-level subckt with its default
// parameters; false when there is no such subckt. `far_reads` may be null.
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

// Counts the rows of `for_each_mosfet_model` in time that grows with the size
// of the netlist, not of the expanded hierarchy: an instance whose counts
// follow from one read before reuses them.
bool model_usage(const Netlist& netlist, std::string_view subckt, ModelUsage& usage);

// No element line at the top level, in any `.if` branch either
bool is_library(const Level& top);

} // namespace spice
