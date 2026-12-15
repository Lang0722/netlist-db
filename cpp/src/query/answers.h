// What the queries answer: plain data, ready to be shown or written as
// JSON (json.h). An answer holds texts, not Syms or indexes: it stays
// valid without the database.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace spice::query {

// A line of a file
struct Loc {
    std::string file; // as the parser opened it
    std::uint32_t line = 0; // from 1
};

// ---------------------------------------------------------------- errors

// A query that cannot be answered
struct QueryError {
    enum class Kind {
        NotFound,         // nothing has the name that was asked for
        BadArgument,      // an argument has a value that the query does not accept
        SourceChanged,    // a file must be read again, and it changed since the load
        SourceUnreadable, // a file must be read again, and it cannot be read
        OverLimit,        // the answer needs more than a limit of the load holds
    };
    Kind kind = Kind::BadArgument;
    std::string message;
    std::vector<std::string> suggestions; // NotFound: names that are close
};

// The name of a kind in answers: `not_found`, `bad_argument`, ...
const char* kind_name(QueryError::Kind kind);

// Sets `error` to "no `what` named `name`", with the names that are close.
// Returns false, as the query does.
bool not_found(QueryError& error, std::string_view what, std::string_view name,
               std::vector<std::string> suggestions);
// Sets `error` to a bad argument. Returns false.
bool bad_argument(QueryError& error, std::string message);

// ----------------------------------------------------------------- pages

// Which part of a list to answer
struct Page {
    static constexpr std::size_t kDefaultLimit = 50;

    std::size_t limit = kDefaultLimit; // 0 gives no item, only the total
    // The `next_cursor` of the page before (a decimal offset), when
    // `has_cursor`; else this is the first page
    bool has_cursor = false;
    std::string cursor;
};

// One page of a list
template <class T>
struct Paged {
    std::vector<T> items;
    std::size_t total = 0; // the items of the whole list
    // The cursor of the next page, when `has_next`; else this is the last
    // page
    bool has_next = false;
    std::string next_cursor;
};

// The items [first, last) of a list: one page of it
struct PageRange {
    std::size_t first = 0;
    std::size_t last = 0;
    std::size_t total = 0;
};

// Sets `range` to the page `page` of a list of `total` items. False, with
// `error`, for a cursor that is not an offset.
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

// --------------------------------------------------------------- answers

// The answer of `subckt_text`: the text of a definition, as its file
// writes it
struct SubcktText {
    std::string name; // the qualified name (`outer>cell`)
    Loc loc;          // the file, and the line of the `.subckt` (or `.macro`)
    std::uint32_t first_line = 0; // the line number of the first line of this page
    // A page of the lines, from the `.subckt` line to the `.ends` line,
    // without line ends. The lines of nested definitions are among them.
    Paged<std::string> lines;
    // What the text does not show (the text of `.include` and `.lib`
    // files), or a definition with no `.ends`
    std::vector<std::string> caveats;
};

} // namespace spice::query
