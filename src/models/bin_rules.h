// The rules of a bin on numbers alone: which limits a bin sets, whether
// its ranges hold the size of a MOSFET, and which sizes HSPICE stops at.
// Nothing here reads a netlist or evaluates an expression.
#pragma once

#include <cmath>
#include <string_view>

#include "text/chars.h"

namespace spice {

// Whether `key` (any letter case) is one of the parameters of a bin that
// its ranges are made of
inline bool is_limit(std::string_view key) {
    static constexpr std::string_view kLimits[] = {"lmin",    "lmax",    "wmin",      "wmax",
                                                   "nfinmin", "nfinmax", "wsheetmin", "wsheetmax"};
    for (std::string_view limit : kLimits) {
        if (equals_ignore_case(key, limit)) return true;
    }
    return false;
}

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

// What a bin limits, when `sets(key)` says which limits (in lower case)
// its card sets. False when it does not set the limits of its level: LMIN
// and LMAX, and WMIN and WMAX; at level 72 (`finfet`), LMIN and LMAX, and
// NFINMIN and NFINMAX, or WSHEETMIN and WSHEETMAX. A bin of level 72
// reads no WMIN and WMAX (decks `k_lw`, `h_six_w_out`).
template <class Sets>
bool across_of(Sets sets, bool finfet, Across& out) {
    if (!sets("lmin") || !sets("lmax")) return false;
    out.width = !finfet && sets("wmin") && sets("wmax");
    out.fins = finfet && sets("nfinmin") && sets("nfinmax");
    out.sheet = finfet && sets("wsheetmin") && sets("wsheetmax");
    return out.width || out.fins || out.sheet;
}

// A range of a bin
struct Range {
    bool set = false;
    double min = 0;
    double max = 0;
};

// A size that HSPICE stops at: which one (`L`, `W`, `NF`, `M`) and its
// value
struct BadSize {
    const char* what = "";
    double value = 0;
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

    // Whether the bins compare the width of one finger: the `WNFLAG` of
    // the line says so, else `.option wnflag` (`option`) does
    bool per_finger(bool option) const { return has_wnflag ? wnflag : option; }

    // The width that the bins compare: W/NF when `per_finger` and NF is
    // above 0; else W.
    double bin_width(bool option) const { return per_finger(option) && nf > 0.0 ? w / nf : w; }

    // The first size that HSPICE stops at, in `bad`: L not positive, W or
    // NF negative (decks `m_l_neg`, `m_l_zero`, `m_w_neg`, `m_nf_neg`).
    // False when it stops at none.
    bool is_bad(BadSize& bad) const {
        if (l <= 0.0) {
            bad = {"L", l};
        } else if (w < 0.0) {
            bad = {"W", w};
        } else if (nf < 0.0) {
            bad = {"NF", nf};
        } else {
            return false;
        }
        return true;
    }
};

// Whether HSPICE stops at the multiplier `m` of a MOSFET line: one that is
// not positive (deck `m_m_zero`)
inline bool is_bad_multiplier(double m, BadSize& bad) {
    if (m > 0.0) return false;
    bad = {"M", m};
    return true;
}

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
