#include "view/file_lines.h"

#include <algorithm>

#include "deck/paths.h"
#include "scan/lines.h"
#include "spice/text.h"
#include "text/chars.h"

namespace spice::view {

using std::size_t;
using std::string;
using std::string_view;

constexpr string_view kByteOrderMark = "\xEF\xBB\xBF";

std::uint32_t breaks_in(string_view text, size_t from, size_t to) {
    return static_cast<std::uint32_t>(std::count(text.begin() + from, text.begin() + to, '\n'));
}

Lines lines_between(const SourceFile& file, size_t from, std::uint32_t line, size_t to) {
    const string_view text = file.text;
    Lines lines;
    lines.start = statement_start(text, from);
    lines.first = line - breaks_in(text, lines.start, from);
    lines.end = std::min(text.find('\n', to), text.size());
    // Lines that a `\` joins are one line in this text, with empty ones behind it
    const auto& joins = file.joins.pieces;
    const auto next =
        std::upper_bound(joins.begin(), joins.end(), lines.end,
                         [](size_t at, const TextJoins::Piece& one) { return at < one.joined; });
    if (next == joins.begin() || std::prev(next)->joined < lines.start) return lines;
    const std::uint32_t last =
        lines.first - file.first_line + breaks_in(text, lines.start, lines.end);
    if (std::prev(next)->line > last) lines.end += std::prev(next)->line - last;
    return lines;
}

Lines statement_at(const SourceFile& file, size_t at, std::uint32_t line) {
    return lines_between(file, at, line, statement_end(file.text, statement_start(file.text, at)));
}

Lines with_comments(const SourceFile& file, Lines lines) {
    const size_t body =
        file.has_title_info && file.title_info.skipped ? file.title_info.line.end() + 1 : 0;
    while (lines.start > body + 1) {
        const size_t above = file.text.rfind('\n', lines.start - 2) + 1; // (npos + 1 is 0)
        if (line_kind(string_view(file.text).substr(above)) != LineKind::Comment) break;
        lines.start = above;
        --lines.first;
    }
    return lines;
}

bool OnDisk::copy(const Lines& lines, string& to) {
    if (starts_.empty()) read();
    const string_view known = string_view(file_.text).substr(lines.start, lines.end - lines.start);
    const size_t first = lines.first - 1, end = first + breaks_in(known, 0, known.size()) + 1;
    if (end >= starts_.size()) return false;
    string raw = bytes_.substr(starts_[first], starts_[end] - starts_[first]);
    if (raw.empty() || (raw.back() != '\n' && raw.back() != '\r')) raw += '\n';
    string text = decode_text(raw).text;
    text.pop_back();
    if (text != known) return false;
    to.append(raw, first == 0 && starts_with(raw, kByteOrderMark) ? kByteOrderMark.size() : 0,
              string::npos); // (it is for the start of a file)
    if (to.back() == '\r') to += '\n';
    return true;
}

void OnDisk::read() {
    string error;
    starts_.push_back(0);
    if (!read_file(file_.path, bytes_, error)) return;
    for (size_t at = 0; at < bytes_.size();
         ++at) { // (decode_text ends a line at a CR without a LF, too)
        if (bytes_[at] == '\n' ||
            (bytes_[at] == '\r' && (at + 1 == bytes_.size() || bytes_[at + 1] != '\n'))) {
            starts_.push_back(at + 1);
        }
    }
    starts_.push_back(bytes_.size());
}

} // namespace spice::view
