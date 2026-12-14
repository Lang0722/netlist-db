// The place where the parser reads: the rest of the text of a file, with
// its byte offset and its line.
//
// A Cursor is a small value. A reader takes it by reference and follows
// one rule, in the whole parser:
//
//     bool read_something(Cursor& c, Something& out);
//
// It returns true and leaves `c` after the text it read, or it returns
// false and leaves `c` where it was. So a caller can try one reader after
// another on the same cursor, and nothing needs to be undone.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "spice/span.h"

namespace spice {

struct Cursor {
    std::string_view rest;  // the text from here to the end of the file
    std::size_t offset = 0; // of `rest` in the text of the file
    std::uint32_t line = 1; // the line of `offset`

    bool at_end() const { return rest.empty(); }
    // The byte `k` bytes from here, or 0 after the end of the text.
    char peek(std::size_t k = 0) const { return k < rest.size() ? rest[k] : '\0'; }
    bool starts_with(char c) const { return !rest.empty() && rest.front() == c; }
    // Whether this place is the start of a line. (`rest` is a part of the
    // text of the file, so the byte before it can be read.)
    bool at_line_start() const { return offset == 0 || rest.data()[-1] == '\n'; }

    // Moves over `n` bytes that hold no line break.
    void skip(std::size_t n) {
        rest.remove_prefix(n);
        offset += n;
    }

    // Moves over `n` bytes that can hold line breaks.
    void skip_lines(std::size_t n) {
        for (char c : rest.substr(0, n)) {
            if (c == '\n') ++line;
        }
        skip(n);
    }

    // If the text here starts with `c`, moves over it.
    bool eat(char c) {
        if (!starts_with(c)) return false;
        skip(1);
        return true;
    }

    Pos pos() const { return Pos{offset, line}; }
};

// The text from `from` up to `to`, a later place of the same file.
inline Span span_between(const Cursor& from, const Cursor& to) {
    return Span(from.offset, to.offset, from.line);
}

// The `len` bytes at `from`.
inline Span span_at(const Cursor& from, std::size_t len) {
    return Span(from.offset, from.offset + len, from.line);
}

// The text of `span`, which was read at or after `base`.
inline std::string_view text_at(const Cursor& base, Span span) {
    return base.rest.substr(span.start - base.offset, span.len);
}

} // namespace spice
