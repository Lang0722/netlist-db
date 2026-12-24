// UTF-16 columns and UTF-8 bytes of a line.
#include "lsp/columns.h"

#include "text/chars.h"

namespace spice::lsp {

namespace {

// What byte `c` adds to the UTF-16 units of a UTF-8 text: the first byte of a
// character counts for all of it, two units past U+FFFF
std::uint32_t units_of(char c) {
    if (continues_character(c)) return 0;
    return static_cast<unsigned char>(c) >= 0xF0 ? 2 : 1;
}

} // namespace

std::uint32_t utf16_column(std::string_view line, std::size_t column) {
    std::uint32_t units = 0;
    for (char c : line.substr(0, column)) units += units_of(c);
    return units;
}

std::size_t byte_column(std::string_view line, std::uint32_t character) {
    std::uint32_t units = 0;
    for (std::size_t at = 0; at < line.size(); ++at) {
        if (units >= character && !continues_character(line[at])) return at;
        units += units_of(line[at]);
    }
    return line.size();
}

} // namespace spice::lsp
