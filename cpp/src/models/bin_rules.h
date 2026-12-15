// The rules of a bin on numbers alone: which limits a bin sets, whether
// its ranges hold the size of a MOSFET, and which sizes HSPICE stops at.
// Nothing here reads a netlist or evaluates an expression.
#pragma once

#include <cmath>
#include <string_view>

namespace spice {

// The base name of a bin: `nch` for the model name `nch.1`. False for a
// name that is not a bin: a bin has a base and a suffix, and no other `.`
// (`a.b.1` is a bin of nothing).
inline bool bin_base(std::string_view name, std::string_view& base) {
    std::size_t dot = name.find('.');
    if (dot == std::string_view::npos || dot == 0 || dot + 1 == name.size()) return false;
    if (name.find('.', dot + 1) != std::string_view::npos) return false;
    base = name.substr(0, dot);
    return true;
}

// `min <= x < max`, a value just below a limit counting as on it: 1e-15
// below (relative) does, 3e-15 below does not.
inline bool within(double x, double min, double max) {
    constexpr double kEdgeTolerance = 2e-15;
    return x >= min - std::fabs(min) * kEdgeTolerance && x < max - std::fabs(max) * kEdgeTolerance;
}

// What a bin limits, besides the length
struct Across {
    bool width = false; // `wmin`, `wmax`
    bool fins = false;  // at level 72: `nfinmin`, `nfinmax`
    bool sheet = false; // at level 72: `wsheetmin`, `wsheetmax`
};

// A range of a bin
struct Range {
    bool set = false;
    double min = 0;
    double max = 0;
};

// The size of a MOSFET, as its bin is chosen
struct Size {
    double l = 0; // L and W, times `.option scale`
    double w = 0;
    double nf = 1;
    // `WNFLAG` on the instance line
    bool has_wnflag = false;
    bool wnflag = false;
    double nfin = 1;   // the fin count, for a bin of level 72
    double wsheet = 0; // the sheet width, for a bin of level 72

    // The width that the bins compare: W/NF when the line's `WNFLAG` says
    // so (else when `.option wnflag`, `per_finger`, does) and NF is above
    // 0; else W.
    double bin_width(bool per_finger) const {
        bool divide = has_wnflag ? wnflag : per_finger;
        return divide && nf > 0.0 ? w / nf : w;
    }
};

// The ranges of a bin
struct Limits {
    double lmin = 0;
    double lmax = 0;
    Range width;
    Range fins;
    Range sheet;

    // Whether these ranges hold a transistor of size `size`. All the
    // ranges of a bin count; the fin count and the sheet width must be
    // above 0.
    bool hold(const Size& size, bool per_finger) const {
        if (!within(size.l, lmin, lmax)) return false;
        if (width.set && !within(size.bin_width(per_finger), width.min, width.max)) return false;
        if (fins.set && !(size.nfin > 0.0 && within(size.nfin, fins.min, fins.max))) return false;
        if (sheet.set && !(size.wsheet > 0.0 && within(size.wsheet, sheet.min, sheet.max))) {
            return false;
        }
        return true;
    }
};

} // namespace spice
