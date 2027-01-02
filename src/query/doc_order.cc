// The reading order of the lines of a deck, through its includes.
#include "query/doc_order.h"

#include <algorithm>
#include <iterator>
#include <limits>

#include "deck/include_lines.h"

namespace spice::query {

DocOrder::DocOrder(const Deck& deck) : deck_(deck) {
    for (std::uint32_t top : deck.top_files) read(top);
}

void DocOrder::read(std::uint32_t file) {
    const SourceFile* f = deck_.files[file].get();
    // The first read only: also ends a cycle of includes
    if (parts_.count(f) != 0) return;
    parts_[f].push_back({0, next_++});
    for_each_include(f->root, [&](const Include& line) {
        const IncludeResult& result = deck_.included(line);
        if (!result.ok()) return;
        read(result.file);
        parts_[f].push_back({line.pos.line + 1, next_++});
    });
}

DocOrder::Key DocOrder::key(const SourceFile* file, std::uint32_t line) const {
    auto found = parts_.find(file);
    if (found == parts_.end()) return {std::numeric_limits<std::size_t>::max(), line};
    const auto& parts = found->second;
    auto after =
        std::upper_bound(parts.begin(), parts.end(), line,
                         [](std::uint32_t l, const std::pair<std::uint32_t, std::size_t>& part) {
                             return l < part.first;
                         });
    return {std::prev(after)->second, line};
}

} // namespace spice::query
