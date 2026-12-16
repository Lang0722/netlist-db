// Positions in the text of a netlist file. The parser never copies text:
// every name, value and statement of the parse tree is a Span of
// SourceFile::text.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace spice {

// A text in a file. Lines count from 1; line 0 is "not there" (`Span::none`),
// so an optional name or value needs no second field.
struct Span {
    std::size_t start = 0;  // byte offset in the text of the file
    std::uint32_t len = 0;  // in bytes (a span holds at most 4 GiB)
    std::uint32_t line = 1; // the line of its first byte

    Span() = default;
    Span(std::size_t start_, std::size_t end_, std::uint32_t line_)
        : start(start_), len(clamp_len(end_ - start_)), line(line_ == 0 ? 1 : line_) {}

    static Span none() {
        Span s;
        s.line = 0;
        return s;
    }

    bool is_set() const { return line != 0; }
    std::size_t end() const { return start + len; }

  private:
    static std::uint32_t clamp_len(std::size_t n) {
        return n > UINT32_MAX ? UINT32_MAX : static_cast<std::uint32_t>(n);
    }
};

// A big deck is mostly spans: keep them at 16 bytes.
static_assert(sizeof(Span) == 16, "Span must stay 16 bytes");

// A byte offset and its line; line 0: no place
struct Pos {
    std::size_t start = 0;
    std::uint32_t line = 0;

    bool is_set() const { return line != 0; }
};

inline std::string_view text_of(std::string_view file_text, Span span) {
    return file_text.substr(span.start, span.len);
}

} // namespace spice
