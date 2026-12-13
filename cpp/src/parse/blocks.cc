#include "parse/blocks.h"

#include <algorithm>
#include <string>

#include "command_names.h"
#include "parse/lib_line.h"
#include "parse/prot.h"
#include "scan/lines.h"
#include "scan/separators.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// The keyword of the dot command at `c` (`.SUBCKT x` gives `SUBCKT`), and
// `after` it. False when `c` is not at a dot command.
bool read_dot_keyword(const Cursor& c, string_view& keyword, Cursor& after) {
    after = c;
    Span word;
    if (!after.eat('.') || !read_key(after, word)) return false;
    keyword = text_at(c, word);
    return true;
}

std::string lower(string_view s) {
    std::string out;
    for (char c : s) out.push_back(ascii_lower(c));
    return out;
}

// Whether `c` is at a `.lib <section>` definition (one word after `.lib`),
// not at a `.lib <file> <section>` call.
bool is_lib_definition(const Cursor& c) {
    string_view keyword;
    Cursor at;
    Span name;
    Cursor next;
    return read_dot_keyword(c, keyword, at) && read_spaces(at) && read_path(at, name) &&
           statement_ends(at, next);
}

// Whether the dot command `keyword` closes a block of `kind`.
bool closes(BlockKind kind, string_view keyword) {
    switch (kind) {
    case BlockKind::Subckt:
        return equals_ignore_case(keyword, "ends") || equals_ignore_case(keyword, "eom");
    case BlockKind::Data: {
        std::string written = lower(keyword);
        return canonical_command(written) == "enddata";
    }
    case BlockKind::Lib:
        return equals_ignore_case(keyword, "endl");
    }
    return false;
}

// When the statement at `c`, with the keyword `keyword`, is one whose text
// the parse of the statements does not read, `next` is set to the place
// after that text: a `.prot` region (to its `.unprot` line, or to the end
// of the text) when `skip_prot`, else a `.prot freelib` block, or a
// `.lib <section>` definition that reads (to its `.endl` line). So the
// pass of `Blocks::scan` reads the file as the parse does: a `.end`,
// `.subckt` or `.ends` line in such text is not a statement.
bool unparsed_text(const Cursor& c, string_view keyword, bool skip_prot, Cursor& next) {
    std::string written = lower(keyword);
    string_view command = canonical_command(written);
    string_view ignored;
    Cursor after;
    read_dot_keyword(c, ignored, after);
    if (command == "protect") {
        if (!skip_prot) {
            Diagnostic report;
            next = after;
            return skip_encrypted_block(next, report);
        }
        std::uint32_t last_line = 0;
        if (!find_unprot(after, next, last_line)) {
            next = c;
            next.skip_lines(c.rest.size());
        }
        return true;
    }
    if (command == "lib") {
        LibLine line;
        Cursor at = after;
        if (read_spaces(at) && read_lib_line(at, line) && !line.is_call) {
            return statement_ends(at, next);
        }
    }
    return false;
}

} // namespace

bool block_at(const Cursor& c, BlockKind& kind) {
    string_view keyword;
    Cursor after;
    if (!read_dot_keyword(c, keyword, after)) return false;
    std::string written = lower(keyword);
    string_view command = canonical_command(written);
    if (command == "subckt" || command == "macro") {
        kind = BlockKind::Subckt;
    } else if (command == "data") {
        kind = BlockKind::Data;
    } else if (command == "lib" && is_lib_definition(c)) {
        kind = BlockKind::Lib;
    } else {
        return false;
    }
    return true;
}

void Blocks::scan(BlockKind kind, Lines& out) const {
    std::vector<std::size_t> open; // the opening lines that are not closed yet
    long level = 0;
    Cursor at = file_;
    skip_blank(at);
    while (!at.at_end()) {
        string_view keyword;
        Cursor after_keyword;
        bool is_command = read_dot_keyword(at, keyword, after_keyword);
        Cursor next;
        if (is_command && unparsed_text(at, keyword, skip_prot_, next)) {
            at = next;
            skip_blank(at);
            continue;
        }
        // every `.end` line ends a top file, as in the parse
        if (top_ && is_command && equals_ignore_case(keyword, "end")) {
            out.has_end = true;
            out.end = at;
            break;
        }
        BlockKind kind_here;
        bool opens = block_at(at, kind_here) && kind_here == kind;
        bool is_close = !opens && is_command && closes(kind, keyword);
        const Cursor start = at;
        skip_statement(at);
        if (opens || is_close) {
            Line line;
            if (opens) {
                ++level;
                open.push_back(out.lines.size());
            } else {
                --level;
                if (!open.empty()) {
                    out.lines[open.back()].close = out.lines.size();
                    open.pop_back();
                }
            }
            // the name after `.subckt` or `.ends`
            Cursor name_at = after_keyword;
            Span name;
            if (kind == BlockKind::Subckt && read_spaces(name_at) && read_name(name_at, name)) {
                line.name = text_at(start, name);
            }
            line.start = start.offset;
            line.after = at;
            line.level = level;
            out.lines.push_back(line);
        }
        skip_blank(at);
    }
    out.min_level.assign(out.lines.size(), 0);
    long low = 0;
    for (std::size_t k = out.lines.size(); k-- > 0;) {
        low = (k + 1 == out.lines.size()) ? out.lines[k].level : std::min(low, out.lines[k].level);
        out.min_level[k] = low;
    }
    out.scanned = true;
}

const Blocks::Lines& Blocks::lines(BlockKind kind) {
    Lines& lines = lines_[static_cast<int>(kind)];
    if (!lines.scanned) scan(kind, lines);
    return lines;
}

std::size_t Blocks::line_at(const Lines& lines, const Cursor& c) {
    auto it = std::lower_bound(
        lines.lines.begin(), lines.lines.end(), c.offset,
        [](const Line& line, std::size_t offset) { return line.start < offset; });
    if (it == lines.lines.end() || it->start != c.offset) return kNoLine;
    return static_cast<std::size_t>(it - lines.lines.begin());
}

const Blocks::Line* Blocks::closing_line(const Lines& lines, const Cursor& c,
                                         const OpenBody* body) {
    std::size_t opening = line_at(lines, c);
    if (opening == kNoLine || lines.lines[opening].close == kNoLine) return nullptr;
    std::size_t closing = lines.lines[opening].close;
    const Line* close = &lines.lines[closing];
    if (body == nullptr) return close;

    auto close_names = [&](string_view name) {
        return !close->name.empty() && !name.empty() && equals_ignore_case(close->name, name);
    };
    if (close_names(lines.lines[opening].name)) return close;
    if (close_names(body->name)) return nullptr;
    // The level after `close` is the level before the failed line. The
    // open bodies close when the level goes `depth` lower.
    long target = close->level - static_cast<long>(body->depth);
    bool bodies_close = closing + 1 < lines.min_level.size() && lines.min_level[closing + 1] <= target;
    return bodies_close ? close : nullptr;
}

Cursor Blocks::skip(const Cursor& c, BlockKind kind, const OpenBody* body) {
    const Line* close = nullptr;
    if (kind == BlockKind::Subckt) {
        close = closing_line(lines(kind), c, body);
    } else {
        close = closing_line(lines(kind), c, nullptr);
        if (close != nullptr && body != nullptr) {
            // a `.subckt` or `.ends` line between the first line and the
            // closing line: the block has no closing line of its own
            const std::vector<Line>& subckt_lines = lines(BlockKind::Subckt).lines;
            auto it = std::upper_bound(
                subckt_lines.begin(), subckt_lines.end(), c.offset,
                [](std::size_t offset, const Line& line) { return offset < line.start; });
            if (it != subckt_lines.end() && it->start < close->start) close = nullptr;
        }
    }
    if (close != nullptr) return close->after;
    Cursor next = c;
    skip_statement(next);
    return next;
}

Cursor Blocks::skip_nested(const Cursor& c) {
    const Lines& subckt_lines = lines(BlockKind::Subckt);
    Cursor end_of_text = c;
    end_of_text.skip_lines(c.rest.size());

    std::size_t opening = line_at(subckt_lines, c);
    bool has_close = opening != kNoLine && subckt_lines.lines[opening].close != kNoLine;
    Cursor next = end_of_text;
    if (has_close) {
        next = subckt_lines.lines[subckt_lines.lines[opening].close].after;
    } else if (subckt_lines.has_end) {
        next = subckt_lines.end;
    }
    // (never a jump back: it would read the same lines again and again)
    return next.offset > c.offset ? next : end_of_text;
}

} // namespace spice
