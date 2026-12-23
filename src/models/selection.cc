// The messages of the model selector.
#include <string>

#include "models/selection.h"
#include "text/number_text.h"

namespace spice {

std::string SelectError::message() const {
    switch (kind) {
    case Kind::NoModel:
        if (name.find('.') != std::string::npos) {
            return "`" + name +
                   "` has a `.`: a MOSFET line cannot name a bin, so HSPICE finds no model of "
                   "that name (deck `q_bin_direct_in` of `scripts/hspice_kit`)";
        }
        return "no NMOS or PMOS card `" + name + "`, nor bins `" + name +
               ".N`, on the instance path of the MOSFET";
    case Kind::NoBin: {
        std::string text = "none of the " + std::to_string(count) + " bins `" + name +
                           ".N` holds L=" + short_number(l) + ", W=" + short_number(w);
        if (bin_w != w) text += " (the bins compare W/NF = " + short_number(bin_w) + ")";
        return text;
    }
    case Kind::MissingLimits:
        return "model `" + name +
               "` has a `.` in its name: it must set LMIN, LMAX, WMIN and WMAX (at level 72: "
               "LMIN, LMAX, and NFINMIN and NFINMAX, or WSHEETMIN and WSHEETMAX), and HSPICE "
               "stops at a bin without them";
    case Kind::Eval:
        return name + ": " + error.message();
    case Kind::TooManyNodes:
        return std::to_string(count) + " nodes before the model name `" + name +
               "`: HSPICE reads at most 7";
    case Kind::DigitFifthWord:
        return "the word `" + word + "` after the fourth node, before the model name `" + name +
               "`: HSPICE wants the model name there, and a model name starts with a letter";
    case Kind::BadSize:
        return name + "=" + short_number(value) + ": HSPICE stops at this size";
    }
    return {};
}

} // namespace spice
