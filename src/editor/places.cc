// Places of a file as written, from the line starts of its text and the
// pieces of its joined lines.
#include "editor/places.h"

#include <algorithm>

namespace spice::editor {

namespace {

using std::string_view;
using Piece = TextJoins::Piece;

// The piece of joined line text on written line `line` (from 0 in the text)
const Piece* piece_on_line(const File& file, std::uint32_t line) {
    const std::vector<Piece>& pieces = file.joins.pieces;
    auto at = std::lower_bound(pieces.begin(), pieces.end(), line,
                               [](const Piece& piece, std::uint32_t l) { return piece.line < l; });
    return at != pieces.end() && at->line == line ? &*at : nullptr;
}

// Line `line` (from 0 in the text) of the joined text, without its line break
string_view text_line(const File& file, std::size_t line) {
    ByteSpan span = line_around(file, file.line_starts[line]);
    string_view found = string_view(file.text).substr(span.start, span.len);
    if (!found.empty() && found.back() == '\r') found.remove_suffix(1);
    return found;
}

// The line of the file (from 0, after `base_line`) that line `line` of the
// text is
std::uint32_t file_line(const File& file, std::size_t line) {
    auto at = static_cast<std::uint32_t>(line);
    return file.lines == nullptr ? at : file.lines->file_line(at + 1) - 1;
}

// The line of the text that line `line` of the file is (both after
// `base_line`); none for a line that the text left out
std::optional<std::size_t> text_line_of(const File& file, std::uint32_t line) {
    if (file.lines == nullptr) return line;
    std::uint32_t found = file.lines->text_line(line + 1);
    if (found == 0) return std::nullopt;
    return found - 1;
}

} // namespace

std::vector<std::size_t> line_starts(string_view text) {
    std::vector<std::size_t> starts = {0};
    for (std::size_t at = text.find('\n'); at != string_view::npos; at = text.find('\n', at + 1)) {
        starts.push_back(at + 1);
    }
    return starts;
}

ByteSpan line_around(const File& file, std::size_t offset) {
    auto next = std::upper_bound(file.line_starts.begin(), file.line_starts.end(), offset);
    std::size_t start = *(next - 1);
    std::size_t end = next == file.line_starts.end() ? file.text.size() : *next - 1;
    return {start, end - start};
}

TextPlace place_of(const File& file, std::size_t offset) {
    string_view text = file.text;
    offset = std::min(offset, text.size());
    const std::vector<Piece>& pieces = file.joins.pieces;
    auto before = [](std::size_t o, const Piece& piece) { return o < piece.joined; };
    auto next = std::upper_bound(pieces.begin(), pieces.end(), offset, before);
    if (next != pieces.begin()) {
        const Piece& piece = *(next - 1);
        std::size_t end = piece.joined + piece.len;
        // (past the joined line, the byte is on a line of its own)
        if (offset <= end || text.substr(end, offset - end).find('\n') == string_view::npos) {
            std::size_t within = std::min(offset - piece.joined, piece.len);
            return {file.base_line + file_line(file, piece.line), piece.column + within};
        }
    }
    auto after = std::upper_bound(file.line_starts.begin(), file.line_starts.end(), offset);
    std::size_t line = static_cast<std::size_t>(after - file.line_starts.begin()) - 1;
    return {file.base_line + file_line(file, line), offset - file.line_starts[line]};
}

std::optional<std::size_t> offset_of(const File& file, TextPlace place) {
    if (place.line < file.base_line || place.line >= end_line(file)) return std::nullopt;
    std::optional<std::size_t> in_text = text_line_of(file, place.line - file.base_line);
    if (!in_text) return std::nullopt;
    auto line = static_cast<std::uint32_t>(*in_text);
    if (const Piece* piece = piece_on_line(file, line)) {
        std::size_t within = place.column > piece->column ? place.column - piece->column : 0;
        return piece->joined + std::min(within, piece->len);
    }
    std::size_t start = file.line_starts[line];
    return start + std::min(place.column, text_line(file, line).size());
}

std::uint32_t end_line(const File& file) {
    return file.base_line + file_line(file, file.line_starts.size() - 1) + 1;
}

bool byte_range(const File& file, TextPlace from, TextPlace to, std::size_t& start,
                std::size_t& stop) {
    if (to.line < file.base_line || from.line >= end_line(file)) return false;
    start = offset_of(file, from).value_or(0);
    stop = std::max(start, offset_of(file, to).value_or(file.text.size()));
    return true;
}

std::optional<string_view> written_line(const File& file, std::uint32_t line) {
    if (line < file.base_line || line >= end_line(file)) return std::nullopt;
    std::optional<std::size_t> in_text = text_line_of(file, line - file.base_line);
    if (!in_text) return std::nullopt;
    auto at = static_cast<std::uint32_t>(*in_text);
    if (const Piece* piece = piece_on_line(file, at)) return string_view(piece->written);
    return text_line(file, at);
}

} // namespace spice::editor
