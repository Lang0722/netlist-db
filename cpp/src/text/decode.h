// The text of a file before it is parsed.
//
// `decode_text` turns the bytes of a file into the text that the parser
// reads. The text is always valid UTF-8, and line `n` of the text is line
// `n` of the file, so every Span points at the right place of the file as
// an editor shows it (when the file has no byte order mark and no `\`
// line joins before that place).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace spice {

struct DecodedText {
    std::string text;
    // The first line with bytes that are not UTF-8, or 0
    std::uint32_t first_non_utf8 = 0;
    // The lines that a lone CR ends, in order
    std::vector<std::uint32_t> lone_cr;
};

// `bytes` as text, in two steps. `decode_text` does both; the loader of a
// `.lib` section does them one by one, because a section is cut out of the
// text between them.
//
// Step 1, `decode_bytes`:
//   - each byte that is not UTF-8 (a `µ` written in Latin-1) becomes its
//     own private character (U+F780 to U+F7FF), so the file is still read
//     and two names that differ in such a byte stay two names;
//   - byte order marks are removed, form feeds become spaces, and lone CR
//     line ends (classic Mac OS) become LF;
//   - `//` comments become `$ ` comments.
//
// Step 2, `join_continued_lines`:
//   - a line that ends with `\` is joined with the next line (`\\` joins
//     with no space). Each removed line break is put back after the joined
//     line, so the line numbers after it stay right.
DecodedText decode_bytes(std::string bytes);
std::string join_continued_lines(std::string text);
DecodedText decode_text(std::string bytes);

// The offset of the first private character of `text` that stands for a
// byte that is not UTF-8, or npos.
std::size_t find_raw_byte(std::string_view text);

// The number of line breaks of `text`.
std::uint32_t count_lines(std::string_view text);

// The number of lines of `text` that are not empty, not comments and not
// in a `.lib <section>` ... `.endl` block.
std::uint32_t count_statement_lines(std::string_view text);

} // namespace spice
