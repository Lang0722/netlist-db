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

// A name and its value as the deck writes it
struct NameText {
    std::string name;
    std::string text; // on one line, without quotes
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

// The order of the answer of `list_subckts`
enum class SubcktSort {
    Name,    // by qualified name, in any letter case
    Copies,  // most copies first; the definitions with no number last
    Devices, // most devices (in the definition itself) first
};

// Sets `sort` to the order that `text` names: `name`, `copies` or
// `devices`, in any letter case.
bool read_subckt_sort(std::string_view text, SubcktSort& sort, QueryError& error);

// One definition in the answer of `list_subckts`
struct SubcktRow {
    std::string name; // the qualified name (`outer>cell`)
    std::size_t ports = 0;
    // The devices of the definition itself: its element lines that are
    // not X lines
    std::size_t devices = 0;
    // The X lines of the deck that call this definition on some instance
    // path from the root. An X line in a definition that the root does
    // not reach counts when it binds to this definition where that
    // definition was checked. No number when the hierarchy was not
    // analysed (diagnostic `hierarchy_too_large`).
    bool has_x_lines = false;
    std::size_t x_lines = 0;
    // The instances in the expanded hierarchy (0: not used). `m` is not
    // multiplied in. When there is no number, `copies_note` says why.
    bool has_copies = false;
    std::uint64_t copies = 0;
    // Why `copies` has no number (no top-level instances, a call cycle,
    // an overflow, a definition that is not used), or a caveat on it.
    // Empty: nothing to say.
    std::string copies_note;
    Loc loc;
};

// An X line that calls a definition: one item of the answer of
// `instances_of`
struct InstanceRef {
    std::string parent;   // the qualified name of the definition that holds the line
    std::string instance; // the name of the X line
    Loc loc;
    std::vector<NameText> overrides; // the parameters of the line, but for `m`
    // The `m` of the line as the deck writes it, when `has_m`. It is
    // reported, never multiplied into the copies.
    bool has_m = false;
    std::string m;
    // The instances of the definition that this line makes in the
    // expanded hierarchy: the copies of the parent on the instance paths
    // where the line binds to the definition (0 in a parent that the root
    // does not reach).
    bool has_copies = false;
    std::uint64_t copies = 0;
    // What makes the answer less certain: a second definition of the
    // subckt or of the parent, `m` <= 0, a name of more than one line
    std::vector<std::string> caveats;
};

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
