// The names close to a name that names nothing.
#include "text/close_names.h"

#include <algorithm>
#include <cstddef>
#include <utility>

#include "text/chars.h"

namespace spice {

namespace {

constexpr std::size_t kMaxNames = 5;
constexpr std::size_t kNotClose = static_cast<std::size_t>(-1);

bool same_letter(char a, char b) { return ascii_lower(a) == ascii_lower(b); }

// Levenshtein distance, in any letter case.
std::size_t edit_distance(std::string_view a, std::string_view b) {
    // `row[j]`: the distance of the part of `a` read so far to `b[0..j)`
    std::vector<std::size_t> row(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); ++j) row[j] = j;
    for (std::size_t i = 0; i < a.size(); ++i) {
        std::size_t diagonal = row[0];
        row[0] = i + 1;
        for (std::size_t j = 0; j < b.size(); ++j) {
            std::size_t next =
                same_letter(a[i], b[j]) ? diagonal : 1 + std::min({diagonal, row[j], row[j + 1]});
            diagonal = row[j + 1];
            row[j + 1] = next;
        }
    }
    return row[b.size()];
}

// The edit distance when at most `limit`; `limit + 1` for a key that only
// holds `wanted`; else kNotClose.
std::size_t closeness(std::string_view wanted, std::size_t limit, std::string_view key) {
    std::size_t longer = std::max(key.size(), wanted.size());
    std::size_t shorter = std::min(key.size(), wanted.size());
    if (longer - shorter <= limit) {
        std::size_t distance = edit_distance(wanted, key);
        if (distance <= limit) return distance;
    }
    bool holds = wanted.size() >= 3 && std::search(key.begin(), key.end(), wanted.begin(),
                                                   wanted.end(), same_letter) != key.end();
    return holds ? limit + 1 : kNotClose;
}

} // namespace

std::vector<std::string> closest_names(std::string_view wanted,
                                       const std::vector<NameChoice>& names) {
    std::size_t limit = std::max<std::size_t>(wanted.size() / 3, 1);
    std::vector<std::pair<std::size_t, std::string>> close; // (distance, shown)
    for (const NameChoice& name : names) {
        std::size_t distance = closeness(wanted, limit, name.key);
        if (distance != kNotClose) close.emplace_back(distance, name.shown);
    }
    std::sort(close.begin(), close.end());
    auto same_name = [](const auto& a, const auto& b) { return a.second == b.second; };
    close.erase(std::unique(close.begin(), close.end(), same_name), close.end());
    std::vector<std::string> shown;
    for (auto& name : close) {
        if (shown.size() == kMaxNames) break;
        shown.push_back(std::move(name.second));
    }
    return shown;
}

} // namespace spice
