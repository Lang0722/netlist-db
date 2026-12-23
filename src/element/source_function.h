// The functions of time of a V, I or P line.
#pragma once

#include <string_view>

#include "text/chars.h"

namespace spice {

// A function of points in time: `pwl`, `pl` (each value comes before its time,
// deck `v_pl`) or `pwlz` (a value can be the word `z`: the source is not
// connected, deck `v_pwlz`)
inline bool is_pwl_function(std::string_view word) {
    return is_one_of(word, {"pwl", "pl", "pwlz"});
}

inline bool is_source_function(std::string_view word) {
    return is_pwl_function(word) || is_one_of(word, {"pulse", "pu", "sin", "cos", "exp", "sffm",
                                                     "am", "pat", "lfsr"});
}

} // namespace spice
