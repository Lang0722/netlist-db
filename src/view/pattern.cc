#include "view/pattern.h"

#include <algorithm>
#include <cstddef>

#include "text/chars.h"

namespace spice::view {

bool fits_pattern(std::string_view name, std::string_view pattern) {
    std::size_t n = 0, p = 0, star = std::string_view::npos, from = 0;
    while (n < name.size()) {
        if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            from = n;
        } else if (p < pattern.size() &&
                   (pattern[p] == '?' || ascii_lower(pattern[p]) == ascii_lower(name[n]))) {
            ++n, ++p;
        } else if (star != std::string_view::npos) {
            p = star + 1;
            n = ++from;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

PatternFit::PatternFit(std::string_view pattern)
    : pattern_(pattern), has_(pattern.size() + 1, false) {
    has_[0] = true;
    skip_stars();
}

void PatternFit::skip_stars() {
    for (std::size_t k = 0; k < pattern_.size(); ++k) {
        if (has_[k] && pattern_[k] == '*') has_[k + 1] = true;
    }
}

void PatternFit::add(std::string_view text) {
    for (const char letter : text) {
        if (!can_fit()) return;
        const char c = ascii_lower(letter);
        // (from the end, so that `has_[k - 1]` is still the one before this letter)
        for (std::size_t k = pattern_.size() + 1; k-- > 0;) {
            const bool stays = k < pattern_.size() && pattern_[k] == '*' && has_[k];
            const char before = k == 0 ? '*' : ascii_lower(pattern_[k - 1]);
            has_[k] = stays || (before != '*' && (before == '?' || before == c) && has_[k - 1]);
        }
        skip_stars();
    }
}

bool PatternFit::can_fit() const { return std::find(has_.begin(), has_.end(), true) != has_.end(); }

void PatternFit::add_key(std::vector<std::uint32_t>& key) const {
    for (std::size_t k = 0; k < has_.size(); ++k) {
        if (k % 32 == 0) key.push_back(0);
        key.back() |= static_cast<std::uint32_t>(has_[k]) << k % 32;
    }
}

} // namespace spice::view
