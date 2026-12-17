// The columns of the protocol: it counts a column of a line in UTF-16 units,
// the engine in bytes. The engine gives the places of a file as written (a
// line and a byte of it) and the text of a line; here the byte of a line
// becomes the column of the editor, and back.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace spice::lsp {

// A place as the protocol names it: a line from 0 and a column in UTF-16 units
struct Position {
    std::uint32_t line = 0;
    std::uint32_t character = 0;
};

// The column of the editor of byte `column` of `line` (past the line: of its
// end)
std::uint32_t utf16_column(std::string_view line, std::size_t column);

// The byte of `line` at column `character` of the editor; a column past the
// end of the line is its end.
std::size_t byte_column(std::string_view line, std::uint32_t character);

} // namespace spice::lsp
