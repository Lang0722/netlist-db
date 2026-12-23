// HSPICE number literals: `1.5`, `1e-9`, `10k`, `1meg`, `10pF`, `20db`.
#pragma once

#include <cstddef>
#include <string_view>

namespace spice {

struct ScannedNumber {
    double value = 0;
    std::size_t len = 0; // the bytes of the literal, with what is ignored
    // At most one scale factor or unit and nothing ignored: `2u` and `1meg`
    // are exact, `2umos` and `10pF` are not.
    bool exact = false;
};

// An optional sign, digits with an optional `.`, an optional exponent
// (`e-3`), then any ASCII letters, digits and `_`. Without an exponent, they
// can start with a scale factor or a unit, in any case:
//   T G MEG X K M U N P F A Z Y   powers of ten (`M` is milli, `MEG` mega)
//   MIL                           25.4e-6
//   MIN HR DAY YR                 seconds
//   DB                            decibels: 20db is 10
// The others are ignored (`10pF`, `1V`, `4k7` is 4000), and so is every letter
// after an exponent (`1e-3k` is 0.001).
bool scan_number(std::string_view s, ScannedNumber& out);

// `word`, which has no quotes, is a number: it starts with one, and what comes
// after it has no operator `*`, `/`, `+` or `-`. HSPICE ignores that text:
// `2^3` is 2, `1.2.3` is 1.2 and `2k#1` is 2000, but `2**3` and `2^3*2` are
// expressions (`r_caret`, `param_points`, `r_digits_hash`, `param_caret_times`
// of scripts/hspice_kit/choices).
bool word_is_number(std::string_view word, double& value);

// `text` is one exact number and nothing else
bool exact_number(std::string_view text, double& value);

} // namespace spice
