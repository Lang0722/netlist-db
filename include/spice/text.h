// The text of a file as the parser reads it: decoded first by `decode_text`,
// also when a caller supplies it (ParseOptions::supply in parser.h).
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

// `bytes` as the parser reads them:
//   - each byte that is not UTF-8 (a Latin-1 `µ`) becomes its own private
//     character (U+F780 to U+F7FF), so names that differ in it stay apart;
//   - byte order marks are removed, form feeds become spaces, lone CR line
//     ends become LF;
//   - `//` comments become `$ ` comments;
//   - a line that ends with `\` is joined with the next (`\\`: with no
//     space), and each removed line break is put back after the joined line.
// The result is valid UTF-8 with line `n` the file's line `n`. A run of whole
// lines (cut after a line break that ends no `\` join) decodes as those lines
// of the whole file do.
DecodedText decode_text(std::string bytes);

} // namespace spice
