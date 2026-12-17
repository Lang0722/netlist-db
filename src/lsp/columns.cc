// UTF-16 columns and UTF-8 bytes of a line.
#include "lsp/columns.h"

namespace spice::lsp {

namespace {

// The bytes of the UTF-8 character that starts with `lead`
std::size_t char_bytes(unsigned char lead) {
    if (lead >= 0xF0) return 4;
    if (lead >= 0xE0) return 3;
    if (lead >= 0xC0) return 2;
    return 1;
}

// Its UTF-16 units: two for a character past U+FFFF
std::uint32_t char_units(std::size_t bytes) { return bytes == 4 ? 2 : 1; }

} // namespace

std::uint32_t utf16_column(std::string_view line, std::size_t column) {
    std::uint32_t units = 0;
    for (std::size_t at = 0; at < line.size() && at < column;) {
        std::size_t bytes = char_bytes(static_cast<unsigned char>(line[at]));
        units += char_units(bytes);
        at += bytes;
    }
    return units;
}

std::size_t byte_column(std::string_view line, std::uint32_t character) {
    std::uint32_t units = 0;
    for (std::size_t at = 0; at < line.size();) {
        if (units >= character) return at;
        std::size_t bytes = char_bytes(static_cast<unsigned char>(line[at]));
        units += char_units(bytes);
        at += bytes;
    }
    return line.size();
}

} // namespace spice::lsp
