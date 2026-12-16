#include "query/names.h"

#include <algorithm>

#include "text/chars.h"

namespace spice::query {

namespace {

constexpr std::size_t kMaxSuggestions = 5;

bool same_letter(char a, char b) { return ascii_lower(a) == ascii_lower(b); }

// Whether `key` holds `wanted`, a name of 3 characters or more
bool holds(std::string_view key, std::string_view wanted) {
    if (wanted.size() < 3) return false;
    return std::search(key.begin(), key.end(), wanted.begin(), wanted.end(), same_letter) !=
           key.end();
}

} // namespace

bool glob_matches(std::string_view pattern, std::string_view text) {
    std::size_t p = 0;
    std::size_t t = 0;
    // The last `*`, and the place in `text` that it is tried at: when the
    // rest does not match, the `*` takes one more character.
    bool has_star = false;
    std::size_t star = 0;
    std::size_t star_text = 0;
    while (t < text.size()) {
        if (p < pattern.size() && (pattern[p] == '?' || same_letter(pattern[p], text[t]))) {
            ++p;
            ++t;
        } else if (p < pattern.size() && pattern[p] == '*') {
            has_star = true;
            star = p;
            star_text = t;
            ++p;
        } else if (has_star) {
            p = star + 1;
            t = ++star_text;
        } else {
            return false;
        }
    }
    return pattern.find_first_not_of('*', p) == std::string_view::npos;
}

std::size_t edit_distance(std::string_view a, std::string_view b) {
    // `row[j]` is the distance of the part of `a` read so far and the
    // first `j` characters of `b`.
    std::vector<std::size_t> row(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); ++j) row[j] = j;
    for (std::size_t i = 0; i < a.size(); ++i) {
        std::size_t diagonal = row[0];
        row[0] = i + 1;
        for (std::size_t j = 0; j < b.size(); ++j) {
            std::size_t next = same_letter(a[i], b[j])
                                   ? diagonal
                                   : 1 + std::min({diagonal, row[j], row[j + 1]});
            diagonal = row[j + 1];
            row[j + 1] = next;
        }
    }
    return row[b.size()];
}

namespace {

// How far the name `key` is from `wanted`, for a suggestion: its distance
// when that is at most `limit`; `limit + 1` for a name that only holds
// `wanted`; `kNotClose` for any other name.
constexpr std::size_t kNotClose = static_cast<std::size_t>(-1);

std::size_t closeness(std::string_view wanted, std::size_t limit, std::string_view key) {
    const std::size_t longer = std::max(key.size(), wanted.size());
    const std::size_t shorter = std::min(key.size(), wanted.size());
    if (longer - shorter <= limit) {
        const std::size_t distance = edit_distance(wanted, key);
        if (distance <= limit) return distance;
    }
    return holds(key, wanted) ? limit + 1 : kNotClose;
}

// The most changes between a name and `wanted` for the two to be close
std::size_t close_limit(std::string_view wanted) {
    return std::max<std::size_t>(wanted.size() / 3, 1);
}

} // namespace

bool is_close_name(std::string_view wanted, std::string_view key) {
    wanted = trim_end(trim_start(wanted));
    return closeness(wanted, close_limit(wanted), key) != kNotClose;
}

std::vector<std::string> suggest_names(std::string_view wanted,
                                       const std::vector<SuggestedName>& names) {
    wanted = trim_end(trim_start(wanted));
    const std::size_t limit = close_limit(wanted);
    // (distance, name): a name that holds `wanted` comes after the close
    // names.
    std::vector<std::pair<std::size_t, std::string>> close;
    for (const SuggestedName& name : names) {
        const std::size_t distance = closeness(wanted, limit, name.key);
        if (distance != kNotClose) close.emplace_back(distance, name.shown);
    }
    std::sort(close.begin(), close.end());
    auto same_name = [](const auto& a, const auto& b) { return a.second == b.second; };
    close.erase(std::unique(close.begin(), close.end(), same_name), close.end());

    std::vector<std::string> suggestions;
    for (auto& [distance, name] : close) {
        if (suggestions.size() == kMaxSuggestions) break;
        suggestions.push_back(std::move(name));
    }
    return suggestions;
}

} // namespace spice::query
