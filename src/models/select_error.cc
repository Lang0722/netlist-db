// The messages of the model selector.
#include <string>

#include "spice/models.h"
#include "text/number_text.h"

namespace spice {

bool SelectError::is_mosfet() const {
    switch (kind) {
    case Kind::NoSubckt:
    case Kind::NodeCount:
    case Kind::Recursive:
    case Kind::TooDeep:
    case Kind::Condition:
        return false;
    case Kind::NoModel:
    case Kind::NoBin:
    case Kind::MissingLimits:
    case Kind::Eval:
    case Kind::TooManyNodes:
    case Kind::DigitFifthWord:
    case Kind::BadSize:
        return true;
    }
    return true;
}

std::string SelectError::message() const {
    const char* not_counted = ": the MOSFETs below it are not counted";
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
    case Kind::NoSubckt:
        return "X line with no definition of subckt `" + name + "`" + not_counted;
    case Kind::NodeCount:
        return "X line with " + std::to_string(count) + " nodes, and subckt `" + name + "` has " +
               std::to_string(ports) + not_counted;
    case Kind::Recursive:
        return "X line inside the definition of subckt `" + name + "`, which it calls" +
               not_counted;
    case Kind::TooDeep:
        return "X line of subckt `" + name + "` below " + std::to_string(kMaxHierarchyDepth) +
               " levels" + not_counted;
    case Kind::Condition:
        return "the `.if` condition `" + name + "` cannot be computed (" + error.message() +
               "): the block is not counted";
    }
    return {};
}

} // namespace spice
