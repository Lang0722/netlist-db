// HSPICE number literals: `1.5`, `1e-9`, `10k`, `1meg`, `10pF`, `20db`.
#pragma once

#include <cstddef>
#include <string_view>

namespace spice {

struct ScannedNumber {
    double value = 0;
    std::size_t len = 0; // the bytes of the literal, with its letters
    // One number with at most one scale factor or unit, and no other
    // letters after it: `2u` and `1meg` are exact, `2umos` and `10pF` are
    // not (HSPICE ignores those letters where it expects a number).
    bool exact = false;
};

// Reads the number at the start of `s`.
//
// Form: an optional sign, digits with an optional `.`, an optional exponent
// (`e-3`), then any ASCII letters. Without an exponent, the letters can
// start with a scale factor or a unit, in any case:
//   T G MEG X K M U N P F A Z Y   powers of ten (`M` is milli, `MEG` mega)
//   MIL                           25.4e-6
//   MIN HR DAY YR                 seconds
//   DB                            decibels: 20db is 10
// HSPICE ignores the other letters (`10pF`, `1V`), and every letter after
// an exponent (`1e-3k` is 0.001).
//
// False when `s` does not start with a number.
bool scan_number(std::string_view s, ScannedNumber& out);

} // namespace spice
