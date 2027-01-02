// A name with letters that are left open: `*` stands for any text, `?` for one character. Large
// and small letters are the same.
#pragma once

#include <string_view>

namespace spice::view {

inline bool is_pattern(std::string_view text) {
    return text.find_first_of("*?") != std::string_view::npos;
}
bool fits_pattern(std::string_view name, std::string_view pattern);

} // namespace spice::view
