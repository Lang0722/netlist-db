// Which model HSPICE uses for a MOSFET: the model of that name, or the bin
// `name.N` whose LMIN..LMAX and WMIN..WMAX hold the transistor's L and W,
// looked up from the line's level to the top.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include "spice/eval.h"
#include "spice/netlist.h"

namespace spice {

// Why no model could be chosen for a MOSFET
struct SelectError {
    enum class Kind {
        NoModel,        // no model of this name, and no bins `name.N`
        NoBin,          // bins `name.N` exist, but none holds this size
        MissingLimits,  // a bin of the name does not set its limits
        Eval,           // a value (L, W, a limit of a bin) could not be computed
        TooManyNodes,   // more than 7 nodes before the model name
        DigitFifthWord, // a word that starts with a digit in the place of the model name
        BadSize,        // L or M not positive, W or NF negative
    };
    Kind kind = Kind::NoModel;
    // The model. Eval, BadSize: what could not be computed (`L`, `LMIN of
    // model nch.1`)
    std::string name;
    std::string word;      // DigitFifthWord: the word
    double l = 0;          // NoBin
    double w = 0;          // NoBin
    double bin_w = 0;      // NoBin: the W the bins compare (W/NF for one finger)
    double value = 0;      // BadSize
    std::size_t count = 0; // NoBin: the bins. TooManyNodes: the nodes
    EvalError error;       // Eval

    std::string message() const;
};

struct Selection {
    const Item<Model>* model = nullptr;
    // The level that defines it, as a depth in the MOSFET's instance path
    // (0: the top level); its parameters are computed there
    std::size_t level = 0;
    // The length and width it was chosen for (after `.option scale`). These and `nf` are set
    // also when no model is chosen: `l` is 0 only when a size cannot be computed or is refused.
    double l = 0;
    double w = 0;
    double nf = 1;       // the number of fingers (`NF`, 1 if not given)
    bool binned = false; // the model is a bin `name.N`
    // The bins of the name looked at before the model, none of which holds
    // the MOSFET: those of the levels below the model's, then those before
    // it at its level
    std::size_t bins_passed = 0;

    std::string_view model_name() const { return model->text((*model)->name); }
};

} // namespace spice
