// The range of a page: the cursor read as a decimal offset.
#include "query/page.h"

#include <cstdint>
#include <string_view>

#include "query/answers.h"
#include "text/chars.h"

namespace spice::query {

namespace {

// Digits after at most one `+`; false for any other text or an overflow.
bool read_offset(std::string_view text, std::size_t& offset) {
    if (!text.empty() && text[0] == '+') text.remove_prefix(1);
    if (text.empty()) return false;
    std::size_t value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return false;
        const auto digit = static_cast<std::size_t>(c - '0');
        if (value > (SIZE_MAX - digit) / 10) return false;
        value = value * 10 + digit;
    }
    offset = value;
    return true;
}

} // namespace

bool page_range(std::size_t total, const Page& page, PageRange& range, QueryError& error) {
    std::size_t offset = 0;
    // A decimal offset, with white space around it
    if (page.has_cursor && !read_offset(trim_end(trim_start(page.cursor)), offset)) {
        return bad_argument(error, "cursor `" + page.cursor +
                                       "` is not a decimal offset: pass the `next_cursor` of "
                                       "the previous page");
    }
    std::size_t left = offset < total ? total - offset : 0;
    range.first = offset;
    range.last = offset + (left < page.limit ? left : page.limit);
    range.total = total;
    return true;
}

} // namespace spice::query
