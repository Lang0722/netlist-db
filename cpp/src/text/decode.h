// The steps of `decode_text` (spice/text.h), and what the loader reads
// from a decoded text.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "spice/text.h"

namespace spice {

// The two steps of `decode_text`. The loader of a `.lib` section does them
// one by one, because a section is cut out of the text between them.
//
// Step 1, `decode_bytes`: the bytes that are not UTF-8, the byte order
// marks, the form feeds, the lone CR line ends and the `//` comments.
// Step 2, `join_continued_lines`: the lines that end with `\`.
DecodedText decode_bytes(std::string bytes);
std::string join_continued_lines(std::string text);

// The offset of the first private character of `text` that stands for a
// byte that is not UTF-8, or npos.
std::size_t find_raw_byte(std::string_view text);

// The number of line breaks of `text`.
std::uint32_t count_lines(std::string_view text);

// The number of lines of `text` that are not empty, not comments and not
// in a `.lib <section>` ... `.endl` block.
std::uint32_t count_statement_lines(std::string_view text);

} // namespace spice
