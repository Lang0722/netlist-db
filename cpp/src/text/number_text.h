// Numbers as text, and as bits.
#pragma once

#include <cstdint>
#include <cstring>
#include <string>

namespace spice {

// The bits of `x`. Two values are the same when their bits are: `0.0` and
// `-0.0` are two, and a NaN equals itself.
inline std::uint64_t bits_of(double x) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &x, sizeof bits);
    return bits;
}

// `x` in scientific notation, with the fewest digits that read back as
// `x`: `1e-6`, `1.2e-4`, `0e0`, `inf`, `NaN`.
std::string exp_text(double x);

// `x` in scientific notation with `digits` digits after the point:
// `1.20e-4` for 2.
std::string exp_text(double x, int digits);

// `x` without an exponent, with the fewest digits that read back as `x`:
// `1`, `2.5`, `0.000001`.
std::string plain_text(double x);

// `x` for a listing, without the noise of its last bits: `1.2e-4`, not
// `1.1999999999999999e-4`. The shortest exact form when it is short; else
// the fewest digits that give `x` back within a relative 1e-12.
std::string short_text(double x);

} // namespace spice
