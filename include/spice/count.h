// A count that can pass 2^64: a few lines of netlist can stand for more
// instances than a number holds.
#pragma once

#include <cstdint>

namespace spice {

using Count = std::uint64_t;
// 2^64 - 1 or more
constexpr Count kCountOverflow = ~Count{0};

// `a + b`, or kCountOverflow past it.
inline Count add_counts(Count a, Count b) {
    return a > kCountOverflow - b ? kCountOverflow : a + b;
}
// `a * b`, or kCountOverflow past it.
inline Count multiply_counts(Count a, Count b) {
    return a != 0 && b > kCountOverflow / a ? kCountOverflow : a * b;
}

} // namespace spice
