// Places in a file of a document as it is written. The engine's text has its
// `\` lines joined (decode.cc), so a byte of a joined line can stand on a
// later line of the file: the joins say where. A place is a line of the file
// (from 0) and a byte of that line.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "editor/document.h"

namespace spice::editor {

struct TextPlace {
    std::uint32_t line = 0;
    std::size_t column = 0;
};

// Where each line of `file.text` starts, for `File::line_starts`
std::vector<std::size_t> line_starts(std::string_view text);

// The written place of byte `offset` of the text (past the text: its end).
// A byte between two pieces of a joined line (the space that a `\` leaves)
// is at the end of the piece before it, and so is its line break.
TextPlace place_of(const File& file, std::size_t offset);

// The byte of the text at `place`, or none for a line the text does not
// cover. A column past the end of its line is the end of the line; one on
// the `\` or the `+` of a joined line, the nearest end of its piece.
std::optional<std::size_t> offset_of(const File& file, TextPlace place);

// The bytes of the text from `from` to `to`, as far as the text covers them.
// False when it covers none.
bool byte_range(const File& file, TextPlace from, TextPlace to, std::size_t& start,
                std::size_t& stop);

// The line after the last line the text covers
std::uint32_t end_line(const File& file);

// The line of the text that holds byte `offset`, without its line break
ByteSpan line_around(const File& file, std::size_t offset);

// Written line `line`, without its line break, or none for a line the text
// does not cover
std::optional<std::string_view> written_line(const File& file, std::uint32_t line);

} // namespace spice::editor
