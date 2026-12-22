#include "deck/lib_file.h"

#include <utility>

#include "command_names.h"
#include "parse/blocks.h"
#include "parse/lib_line.h"
#include "scan/separators.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// `visit(start, line)`, with the line break in `line`
template <class Visit>
void for_each_line(string_view text, Visit visit) {
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t newline = text.find('\n', start);
        std::size_t end = newline == kNotFound ? text.size() : newline + 1;
        visit(start, text.substr(start, end - start));
        start = end;
    }
}

// The name of a section on its `.lib` line, from `rest` (after the spaces
// that follow `.lib`): the whole first word, up to a space, a comma or a `$`
// comment. So `.lib tt` does not define `tt-lv`, nor `.lib tt-lv` define
// `tt`. Not probed (golden/NOTES.md, "Choices not probed").
string_view section_name(string_view rest) {
    std::size_t len = 0;
    while (len < rest.size()) {
        Char ch = first_char(rest.substr(len));
        if (is_whitespace(ch.code) || ch.code == ',' || ch.code == '$') break;
        len += ch.len;
    }
    return rest.substr(0, len);
}

// The start of the run of blank lines that ends at `at` (a line start), not
// before `floor` (an earlier line start)
std::size_t blank_lines_before(string_view text, std::size_t at, std::size_t floor) {
    while (at > floor) {
        // The line before `at` starts after the line break before its own
        std::size_t newline = text.substr(0, at - 1).rfind('\n');
        std::size_t line = newline == kNotFound ? 0 : newline + 1;
        if (!trim_start(text.substr(line, at - line)).empty()) break;
        at = line;
    }
    return at;
}

// The text of the line that starts at `start`, after its spaces
Cursor cursor_at(string_view text, std::size_t start) {
    Cursor c{text.substr(start), start, 1};
    skip_spaces(c);
    return c;
}

// `.lib`, or a short form of it
bool read_lib_keyword(Cursor& c) {
    Cursor at = c;
    Span word;
    if (!at.eat('.') || !read_key(at, word) || command_of(text_at(c, word)) != "lib") return false;
    c = at;
    return true;
}

// `.lib <section>`, by the rule of the parser
bool is_definition(const Cursor& c) {
    BlockKind kind{};
    return block_at(c, kind) && kind == BlockKind::Lib;
}

} // namespace

LibFile::LibFile(DecodedText text) : text_(std::move(text)) {
    std::uint32_t number = 0;
    for_each_line(text_.text, [&](std::size_t start, string_view line) {
        SectionLine found;
        found.start = start;
        found.end = start + line.size();
        found.number = number++;
        Cursor at = cursor_at(text_.text, start);
        if (ends_section(at.rest)) {
            found.opens = false;
        } else if (Cursor name = at; read_lib_keyword(name) && read_spaces(name)) {
            found.opens = true;
            found.defines = is_definition(at);
            found.name = name.offset;
            found.name_len = section_name(line.substr(name.offset - start)).size();
        } else {
            return;
        }
        lines_.push_back(found);
    });
    index_sections();
}

// For each name, the first `.lib` line of it opens a section, which the
// first `.endl` line after it closes; a `.lib` line inside the section is a
// part of it, and an `.endl` line outside a section closes nothing. The next
// line of the name after that `.endl` opens the next section of the name,
// and a later section of the name wins. Each name is followed on its own: a
// section of one name can start inside a section of another.
void LibFile::index_sections() {
    constexpr std::size_t kNone = static_cast<std::size_t>(-1);
    string_view text = text_.text;
    // next_close[k]: the first `.endl` line at or after lines_[k]
    std::vector<std::size_t> next_close(lines_.size() + 1, kNone);
    for (std::size_t k = lines_.size(); k-- > 0;) {
        next_close[k] = lines_[k].opens ? next_close[k + 1] : k;
    }
    // By name: the `.endl` line that closes its open section, or kNone when
    // no line closes it
    std::unordered_map<std::string, std::size_t> open_until;
    for (std::size_t k = 0; k < lines_.size(); ++k) {
        const SectionLine& line = lines_[k];
        if (!line.opens || line.name_len == 0) continue;
        std::string name = ascii_lower(text.substr(line.name, line.name_len));
        auto open = open_until.find(name);
        if (open != open_until.end() && (open->second == kNone || open->second > k)) continue;
        std::size_t close = next_close[k + 1];
        open_until[name] = close;
        if (close == kNone) continue;
        Section& found = sections_[name];
        found.start = line.name + line.name_len;
        found.end = blank_lines_before(text, lines_[close].start, line.end);
        found.lines_before = line.number;
    }
}

bool LibFile::section(string_view section, std::string& body,
                      std::uint32_t& lines_before) const {
    auto found = sections_.find(ascii_lower(section));
    if (found == sections_.end()) return false;
    const Section& at = found->second;
    body.assign(string_view(text_.text).substr(at.start, at.end - at.start));
    lines_before = at.lines_before;
    return true;
}

std::vector<std::string> LibFile::defined_sections() const {
    std::vector<std::string> names;
    string_view text = text_.text;
    bool in_section = false;
    for (const SectionLine& line : lines_) {
        if (!line.opens) {
            in_section = false;
            continue;
        }
        if (in_section) continue; // a part of the section
        if (!line.defines) continue;
        in_section = true;
        string_view name = text.substr(line.name, line.name_len);
        bool known = false;
        for (const std::string& seen : names) known = known || equals_ignore_case(seen, name);
        if (!known) names.emplace_back(name);
    }
    return names;
}

void blank_section_lines(std::string& body) {
    // The lines are found first: `body` would change under a string_view
    std::vector<std::pair<std::size_t, std::size_t>> blanks; // start, length
    for_each_line(body, [&](std::size_t start, string_view line) {
        if (!is_definition(cursor_at(body, start))) return;
        blanks.emplace_back(start, trim_end(line).size());
    });
    for (const auto& blank : blanks) body.replace(blank.first, blank.second, blank.second, ' ');
}

} // namespace spice
