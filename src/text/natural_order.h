// The order in which a reader expects names with numbers: `a2` before `a10`, in any letter case.
#pragma once

#include <cstddef>
#include <string_view>

#include "text/chars.h"

namespace spice {

// Less than 0, 0 or more than 0, as `a` comes before `b`, with it or after it
inline int compare_natural(std::string_view a, std::string_view b) {
    std::size_t i = 0, j = 0;
    const auto is_digit_at = [](std::string_view s, std::size_t k) {
        return k < s.size() && is_ascii_digit(s[k]);
    };
    while (i < a.size() && j < b.size()) {
        if (!is_digit_at(a, i) || !is_digit_at(b, j)) {
            const auto x = static_cast<unsigned char>(ascii_lower(a[i++]));
            const auto y = static_cast<unsigned char>(ascii_lower(b[j++]));
            if (x != y) return x < y ? -1 : 1;
            continue;
        }
        // Two numbers: the longer one is greater, without the zeros at its start.
        while (a[i] == '0' && is_digit_at(a, i + 1)) ++i;
        while (b[j] == '0' && is_digit_at(b, j + 1)) ++j;
        std::size_t i_end = i, j_end = j;
        while (is_digit_at(a, i_end)) ++i_end;
        while (is_digit_at(b, j_end)) ++j_end;
        if (i_end - i != j_end - j) return i_end - i < j_end - j ? -1 : 1;
        const int order = a.substr(i, i_end - i).compare(b.substr(j, j_end - j));
        if (order != 0) return order;
        i = i_end;
        j = j_end;
    }
    return static_cast<int>(i < a.size()) - static_cast<int>(j < b.size());
}

} // namespace spice
