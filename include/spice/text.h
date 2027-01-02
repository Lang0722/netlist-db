// The text of a file as the parser reads it: decoded first by `decode_text`,
// also when a caller supplies it (ParseOptions::supply in parser.h).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace spice {

// Where the lines that a `\` joins are written. A joined line is read as one,
// so a byte of it can stand on a later line of the file; each line of a join
// is one piece of the joined line. Lines that no `\` joins have no piece:
// line `n` of the joined text is line `n` as written.
struct TextJoins {
    struct Piece {
        // `len` bytes of the joined text from `joined`, written from byte
        // `column` of line `line` (from 0)
        std::size_t joined = 0;
        std::size_t len = 0;
        std::uint32_t line = 0;
        std::size_t column = 0;
        std::string written; // the line as written, without its line break

        bool operator==(const Piece& other) const;
    };
    std::vector<Piece> pieces; // in text order, one per line of a join
};

struct DecodedText {
    std::string text;
    // The bytes are no text (an encrypted or a compressed file): `text` is empty
    bool is_binary = false;
    // The first line with bytes that are not UTF-8, or 0
    std::uint32_t first_non_utf8 = 0;
    // The lines that a lone CR ends, in order
    std::vector<std::uint32_t> lone_cr;
    // The lines with a `;` comment, in order
    std::vector<std::uint32_t> semicolon;
    // Where the lines that `decode_text` joins are written
    TextJoins joins;

    // All of it is the same: then the parser makes the same of both
    bool operator==(const DecodedText& other) const;
};

// `bytes` as the parser reads them:
//   - each byte that is not UTF-8 (a Latin-1 `µ`) becomes its own private
//     character (U+F780 to U+F7FF), so names that differ in it stay apart;
//   - byte order marks are removed, form feeds become spaces, lone CR line
//     ends become LF;
//   - the encrypted lines below a `.prot freelib` line become blanks: only
//     HSPICE can read them;
//   - `//` comments become `$ ` comments, and `;` comments `$` comments;
//   - a line that ends with `\` is joined with the next (`\\`: with no
//     space), and each removed line break is put back after the joined line.
// The result is valid UTF-8 with line `n` the file's line `n`. A run of whole
// lines (cut after a line break that ends no `\` join, and not inside encrypted
// lines) decodes as those lines of the whole file do.
DecodedText decode_text(std::string bytes);

} // namespace spice
