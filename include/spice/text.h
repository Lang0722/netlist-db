// The text of a file as the parser reads it.
//
// The parser does not read the bytes of a file as they are: it decodes
// them first (`decode_text`). A caller that gives the parser a text in
// place of a file (ParseOptions::supply in parser.h) gives it in this
// form, so that the two read alike.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace spice {

struct DecodedText {
    std::string text;
    // The first line with bytes that are not UTF-8, or 0
    std::uint32_t first_non_utf8 = 0;
    // The lines that a lone CR ends, in order
    std::vector<std::uint32_t> lone_cr;
};

// `bytes` as the parser reads a file before it parses it:
//   - each byte that is not UTF-8 (a `µ` written in Latin-1) becomes its
//     own private character (U+F780 to U+F7FF), so the file is still read
//     and two names that differ in such a byte stay two names;
//   - byte order marks are removed, form feeds become spaces, and lone CR
//     line ends (classic Mac OS) become LF;
//   - `//` comments become `$ ` comments;
//   - a line that ends with `\` is joined with the next line (`\\` joins
//     with no space). Each removed line break is put back after the joined
//     line, so the line numbers after it stay right.
//
// The text is always valid UTF-8, and line `n` of the text is line `n` of
// the file, so every Span points at the right place of the file as an
// editor shows it (when the file has no byte order mark and no `\` line
// joins before that place). The text of a run of whole lines of a file
// (cut after a line break that ends no `\` join) reads as those lines of
// the text of the whole file.
DecodedText decode_text(std::string bytes);

} // namespace spice
