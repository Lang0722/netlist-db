// The place where the parser reads. Every reader `bool read_x(Cursor& c, X&
// out)` either returns true with `c` after what it read, or false with `c`
// unchanged, so a caller can try readers one after another.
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
    // 0 after the end of the text
    char peek(std::size_t k = 0) const { return k < rest.size() ? rest[k] : '\0'; }
    bool starts_with(char c) const { return !rest.empty() && rest.front() == c; }
    // `rest` is a part of the file's text, so the byte before it can be read
    bool at_line_start() const { return offset == 0 || rest.data()[-1] == '\n'; }

    // `n` bytes with no line break
    void skip(std::size_t n) {
        rest.remove_prefix(n);
        offset += n;
    }

    void skip_lines(std::size_t n) {
        for (char c : rest.substr(0, n)) {
            if (c == '\n') ++line;
        }
        skip(n);
    }

    bool eat(char c) {
        if (!starts_with(c)) return false;
        skip(1);
        return true;
    }

    Pos pos() const { return Pos{offset, line}; }
};

// `to` is a later place of the same file
inline Span span_between(const Cursor& from, const Cursor& to) {
    return Span(from.offset, to.offset, from.line);
}

inline Span span_at(const Cursor& from, std::size_t len) {
    return Span(from.offset, from.offset + len, from.line);
}

// `span` was read at or after `base`
inline std::string_view text_at(const Cursor& base, Span span) {
    return base.rest.substr(span.start - base.offset, span.len);
}

} // namespace spice
