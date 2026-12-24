// The pages of a list answer: at most `limit` items after the offset that
// the cursor gives, the size of the whole list, and the cursor of the next
// page (none on the last).
#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace spice::query {

struct QueryError;

// Which part of a list to answer
struct Page {
    static constexpr std::size_t kDefaultLimit = 50;

    std::size_t limit = kDefaultLimit; // 0 gives no item, only the total
    // The previous page's `next_cursor` (a decimal offset); none: first page
    bool has_cursor = false;
    std::string cursor;
};

template <class T>
struct Paged {
    std::vector<T> items;
    std::size_t total = 0; // the items of the whole list
    // None: this is the last page
    bool has_next = false;
    std::string next_cursor;
};

// The items [first, last) of a list; none, at its end, for a cursor past it
struct PageRange {
    std::size_t first = 0;
    std::size_t last = 0;
    std::size_t total = 0;
};

// False, with `error`, for a cursor that is not an offset
bool page_range(std::size_t total, const Page& page, PageRange& range, QueryError& error);

// A page with the size and the cursor of `range`, and no items yet
template <class T>
Paged<T> paged(const PageRange& range, const Page& page) {
    Paged<T> result;
    result.items.reserve(range.last - range.first);
    result.total = range.total;
    result.has_next = page.limit > 0 && range.last < range.total;
    if (result.has_next) result.next_cursor = std::to_string(range.last);
    return result;
}

// The page of `items` that `page` asks for
template <class T>
bool page_of(std::vector<T> items, const Page& page, Paged<T>& answer, QueryError& error) {
    PageRange range;
    if (!page_range(items.size(), page, range, error)) return false;
    answer = paged<T>(range, page);
    for (std::size_t k = range.first; k < range.last; ++k) {
        answer.items.push_back(std::move(items[k]));
    }
    return true;
}

} // namespace spice::query
