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
    std::string_view text;  // of the whole file
    std::size_t offset = 0; // of this place in `text`
    std::uint32_t line = 1; // the line of `offset`

    std::string_view rest() const { return {text.data() + offset, text.size() - offset}; }
    bool at_end() const { return offset == text.size(); }
    // 0 after the end of the text
    char peek(std::size_t k = 0) const {
        return offset + k < text.size() ? text[offset + k] : '\0';
    }
    bool starts_with(char c) const { return !at_end() && text[offset] == c; }
    bool at_line_start() const { return offset == 0 || text[offset - 1] == '\n'; }

    // `n` bytes with no line break
    void skip(std::size_t n) { offset += n; }

    void skip_lines(std::size_t n) {
        for (char c : rest().substr(0, n)) {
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

// The text of `span`, a part of the file `c` is in
inline std::string_view text_at(const Cursor& c, Span span) {
    return c.text.substr(span.start, span.len);
}

} // namespace spice
