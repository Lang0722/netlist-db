// Positions in the text of a netlist file.
//
// The parser never copies text. Every name, value and statement of the
// parse tree is a Span: where the text starts in its file, how long it is,
// and the line it is on. The file keeps its text (SourceFile::text), and
// `text_of` gives the characters of a span.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace spice {

// A text in a file. Lines are counted from 1; a span with line 0 is "no
// text" (see `Span::none`), which is how an optional name or value is kept
// without a second field.
struct Span {
    std::size_t start = 0;  // byte offset in the text of the file
    std::uint32_t len = 0;  // in bytes (a span holds at most 4 GiB)
    std::uint32_t line = 1; // the line of its first byte

    Span() = default;
    Span(std::size_t start_, std::size_t end_, std::uint32_t line_)
        : start(start_), len(clamp_len(end_ - start_)), line(line_ == 0 ? 1 : line_) {}

    // The span that stands for "not there".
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

// A place in a file: a byte offset and its line. A Pos with line 0 is "no
// place".
struct Pos {
    std::size_t start = 0;
    std::uint32_t line = 0;

    bool is_set() const { return line != 0; }
};

// The characters of `span` in `file_text`, the text of its file.
inline std::string_view text_of(std::string_view file_text, Span span) {
    return file_text.substr(span.start, span.len);
}

} // namespace spice
