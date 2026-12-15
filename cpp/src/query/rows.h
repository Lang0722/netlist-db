// Lists kept side by side in one flat list, and a part of a list to read.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace spice::query {

// A part of a list, to read
template <class T>
struct View {
    const T* first = nullptr;
    const T* last = nullptr;

    const T* begin() const { return first; }
    const T* end() const { return last; }
    std::size_t size() const { return static_cast<std::size_t>(last - first); }
    bool empty() const { return first == last; }
    const T& operator[](std::size_t k) const { return first[k]; }
};

// Lists of numbers in rows: the row `r` is `items[start[r]]` up to
// `items[start[r + 1]]`. It is built a row at a time: the items of the
// row are added to `items`, then `end_row`.
struct Rows {
    std::vector<std::uint32_t> start{0};
    std::vector<std::uint32_t> items;

    void end_row() { start.push_back(static_cast<std::uint32_t>(items.size())); }
    std::size_t rows() const { return start.size() - 1; }
    View<std::uint32_t> row(std::size_t r) const {
        return {items.data() + start[r], items.data() + start[r + 1]};
    }
};

} // namespace spice::query
