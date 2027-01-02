// The steps of `decode_text` (spice/text.h), and counts the loader takes of a
// decoded text.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "spice/text.h"

namespace spice {

// The two steps of `decode_text`, apart because the loader of a `.lib`
// section cuts the section out between them. `decode_bytes`: bytes that are
// not UTF-8, byte order marks, form feeds, lone CRs, encrypted lines, `//` and
// `;` comments.
// `join_continued_lines`: lines that end with `\`, and where each piece of a
// joined line is written.
DecodedText decode_bytes(std::string bytes);
std::string join_continued_lines(std::string text, TextJoins& joins);

// The same text, and U+F700 + byte for each byte that is not UTF-8
std::string to_utf8(std::string bytes);

// The offset of the first character that stands for a byte that is not
// UTF-8, or npos
std::size_t find_raw_byte(std::string_view text);

// The number of line breaks
std::uint32_t count_lines(std::string_view text);

} // namespace spice
