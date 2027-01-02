#include "parse/text_notes.h"

#include <string_view>
#include <utility>

#include "messages.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// At the line `line` of the file
void add_note(SourceFile& file, Diagnostic note, std::uint32_t line) {
    std::size_t at = 0;
    for (std::uint32_t k = file.first_line; k < line; ++k) {
        const std::size_t newline = file.text.find('\n', at);
        if (newline == kNotFound) break;
        at = newline + 1;
    }
    note.pos = Pos{at, line};
    file.root.diagnostics.push_back(std::move(note));
}

} // namespace

void note_bytes(SourceFile& file) {
    if (file.first_non_utf8 != 0) add_note(file, messages::encoding(), file.first_non_utf8);
    if (!file.lone_cr.empty()) add_note(file, messages::lone_cr(), file.lone_cr.front());
}

void note_comments(SourceFile& file) {
    const bool has_title = file.has_title_info && file.title_info.skipped;
    auto first = file.semicolon.begin();
    if (has_title && first != file.semicolon.end() && *first == 1) ++first;
    if (first == file.semicolon.end()) return;
    if (file.has_after_end && *first > file.after_end.line) return;
    add_note(file, messages::semicolon(), *first);
    Diagnostic& error = file.root.diagnostics.back();
    const string_view line = string_view(file.text).substr(error.pos.start);
    Quotes quotes;
    const std::size_t column = dollar_comment(line.substr(0, line.find('\n')), quotes);
    if (column == kNotFound) return;
    error.at = Span(error.pos.start + column, error.pos.start + column + 1, *first);
}

void note_encrypted(SourceFile& file) {
    if (!file.is_binary) return;
    file.root.add(RecordKind::EncryptedBlock, file.root.encrypted_blocks, EncryptedBlock{1, 1});
    add_note(file, messages::encrypted_file(), 1);
}

} // namespace spice
