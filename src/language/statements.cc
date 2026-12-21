// The statements of a text, read line by line with the scanner's rules: a
// line is blank, a comment, or starts a statement that `skip_statement`
// ends. The text is the parser's (decoded, `\` lines joined); the lines are
// those of the text as written, by the joins.
#include "language/statements.h"

#include <optional>
#include <string_view>
#include <utility>

#include "command_names.h"
#include "editor/places.h"
#include "parse/blocks.h"
#include "parse/lib_line.h"
#include "parse/prot.h"
#include "parse/records.h"
#include "parse/unread_block.h"
#include "scan/cursor.h"
#include "scan/lines.h"
#include "scan/separators.h"
#include "scan/words.h"
#include "spice/text.h"
#include "text/chars.h"

namespace spice::language {

namespace {

using editor::File;
using std::string_view;

class Reader {
  public:
    explicit Reader(const File& file) : file_(file) {}

    TextStatements read();

  private:
    void statement(Cursor& c);
    // The rows of a `.data` block up to its `.enddata` line, at `rows`
    void data_rows(Cursor& c, std::size_t rows);
    // The written line of the last byte before `end`, a line start
    std::uint32_t line_before(std::size_t end) const;
    // The start of line `line` (from 0), or the end of the text
    Cursor at_line(std::uint32_t line) const;
    void add_comments(std::uint32_t first, std::uint32_t last);

    const File& file_;
    TextStatements out_;
    std::optional<std::uint32_t> lead_; // the blank and comment lines so far
    bool in_section_ = false;           // a `.lib <section>` is open
};

bool is_comment_or_blank(string_view line, bool& comment) {
    std::size_t at = after_spaces(line, 0);
    comment = at < line.size() && (line[at] == '*' || line[at] == '$');
    return at == line.size() || comment;
}

TextStatements Reader::read() {
    Cursor c{file_.text, 0, 1};
    while (!c.at_end()) {
        bool comment = false;
        if (!is_comment_or_blank(c.rest.substr(0, line_len(c.rest)), comment)) {
            statement(c);
            continue;
        }
        if (comment) out_.comments.push_back(c.line - 1);
        if (!lead_) lead_ = c.line - 1;
        c = at_line(c.line);
    }
    const std::vector<std::size_t>& starts = file_.line_starts;
    bool ends_line = file_.text.empty() || file_.text.back() == '\n';
    std::size_t lines = starts.size() - (ends_line ? 1 : 0);
    out_.last_line = lines == 0 ? 0 : static_cast<std::uint32_t>(lines - 1);
    return std::move(out_);
}

void Reader::statement(Cursor& c) {
    Statement s;
    s.first = c.line - 1;
    s.lead = lead_.value_or(s.first);
    lead_.reset();
    skip_spaces(c);
    Cursor after = c;
    Span key;
    if (after.eat('.') && read_key(after, key)) s.command = command_of(text_at(c, key));
    const std::string& command = s.command;

    BlockKind kind{};
    std::size_t rows = kNotFound;     // a `.data` block: where its `.enddata` line starts
    bool encrypted = false;           // `.prot freelib`: `after` is before its `.unprot` line
    if (command == "subckt" || command == "macro") {
        s.opens = Block::Subckt;
    } else if (command == "ends" || command == "eom") {
        s.closes = Block::Subckt;
    } else if (!in_section_ && block_at(c, kind) && kind == BlockKind::Lib) {
        // (inside a section, a `.lib <section>` line is blanked: section.cc)
        s.opens = Block::Lib;
        in_section_ = true;
    } else if (in_section_ && ends_section(c.rest)) {
        s.closes = Block::Lib;
        in_section_ = false;
    } else if (command == "if") {
        s.opens = Block::If;
    } else if (command == "endif") {
        s.closes = Block::If;
    } else if (command == "data") {
        rows = enddata_line(after.rest);
        if (rows != kNotFound) s.opens = Block::Data;
    } else if (command == "protect") {
        s.opens = Block::Prot;
        Diagnostic ignored;
        encrypted = skip_encrypted_block(after, ignored);
    } else if (command == "unprot") {
        s.closes = Block::Prot;
    }

    if (s.opens == Block::Data || encrypted) {
        // Its rows are no statements: the statement is its first line
        s.last = editor::place_of(file_, line_end(c).offset).line;
        out_.statements.push_back(std::move(s));
        if (encrypted) {
            c = at_line(after.line);
        } else {
            data_rows(c, after.offset + rows);
        }
        return;
    }
    Cursor end = c;
    if (opens_unread_block(command)) {
        // A `.variation` block is one statement of the parser, up to its
        // `.end_variation` line or the end of the text
        find_block_end(after, command, end);
    } else {
        skip_statement(end);
    }
    s.last = line_before(end.offset);
    add_comments(s.first + 1, s.last);
    c = at_line(s.last + 1);
    out_.statements.push_back(std::move(s));
}

void Reader::data_rows(Cursor& c, std::size_t rows) {
    Statement close;
    c = at_line(c.line - 1);
    c.skip_lines(rows - c.offset);
    close.lead = close.first = c.line - 1;
    close.command = "enddata";
    close.closes = Block::Data;
    Cursor end = c;
    skip_statement(end);
    close.last = line_before(end.offset);
    c = at_line(close.last + 1);
    out_.statements.push_back(std::move(close));
}

std::uint32_t Reader::line_before(std::size_t end) const {
    std::size_t at = end;
    if (at > 0 && at <= file_.text.size() && file_.text[at - 1] == '\n') --at;
    return editor::place_of(file_, at).line;
}

Cursor Reader::at_line(std::uint32_t line) const {
    string_view text = file_.text;
    std::size_t start = line < file_.line_starts.size() ? file_.line_starts[line] : text.size();
    return Cursor{text.substr(start), start, line + 1};
}

void Reader::add_comments(std::uint32_t first, std::uint32_t last) {
    for (std::uint32_t line = first; line <= last && line < file_.line_starts.size(); ++line) {
        Cursor c = at_line(line);
        bool comment = false;
        if (is_comment_or_blank(c.rest.substr(0, line_len(c.rest)), comment) && comment) {
            out_.comments.push_back(line);
        }
    }
}

} // namespace

TextStatements read_statements(std::string text) {
    DecodedText decoded = decode_text(std::move(text));
    File file;
    file.text = std::move(decoded.text);
    file.joins = std::move(decoded.joins);
    file.line_starts = editor::line_starts(file.text);
    return Reader(file).read();
}

} // namespace spice::language
