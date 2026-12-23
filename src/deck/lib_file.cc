#include "deck/lib_file.h"

#include <algorithm>
#include <unordered_set>
#include <utility>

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
    Cursor c{text, start, 1};
    skip_spaces(c);
    return c;
}

// `.lib`, or a short form of it
bool read_lib_keyword(Cursor& c) {
    Cursor at = c;
    std::string command;
    if (!read_command(at, command) || command != "lib") return false;
    c = at;
    return true;
}

} // namespace

LibFile::LibFile(DecodedText text) : text_(std::move(text)) {
    std::uint32_t number = 0;
    for_each_line(text_.text, [&](std::size_t start, string_view line) {
        SectionLine found;
        found.start = start;
        found.end = start + line.size();
        found.number = number++;
        Cursor name = cursor_at(text_.text, start);
        if (ends_section(name.rest())) {
            found.opens = false;
        } else if (read_lib_keyword(name) && read_spaces(name)) {
            found.opens = true;
            found.defines = is_section_definition(name);
            found.name = name.offset;
            found.name_len = section_name(line.substr(name.offset - start)).size();
        } else {
            return;
        }
        lines_.push_back(found);
    });
    index_sections();
}

// The first `.lib` line of a name since the last `.endl` line opens a
// section, which the next `.endl` line closes; a later section of the name
// wins. So a section of one name can start inside a section of another.
void LibFile::index_sections() {
    string_view text = text_.text;
    std::unordered_map<std::string, const SectionLine*> open; // by name
    for (const SectionLine& line : lines_) {
        if (line.opens) {
            if (line.name_len == 0) continue;
            open.emplace(ascii_lower(text.substr(line.name, line.name_len)), &line);
            continue;
        }
        for (const auto& [name, first] : open) {
            sections_[name] = Section{first->name + first->name_len,
                                      blank_lines_before(text, line.start, first->end),
                                      first->number};
        }
        open.clear();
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
    std::unordered_set<std::string> known; // in lower case
    bool in_section = false;
    for (const SectionLine& line : lines_) {
        if (!line.opens) {
            in_section = false;
        } else if (!in_section && line.defines) {
            in_section = true;
            string_view name = string_view(text_.text).substr(line.name, line.name_len);
            if (known.insert(ascii_lower(name)).second) names.emplace_back(name);
        }
    }
    return names;
}

void blank_section_lines(std::string& body) {
    for_each_line(body, [&](std::size_t start, string_view line) {
        Cursor c = cursor_at(body, start);
        if (!read_lib_keyword(c) || !is_section_definition(c)) return;
        std::fill_n(&body[start], trim_end(line).size(), ' ');
    });
}

} // namespace spice
