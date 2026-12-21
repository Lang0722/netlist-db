#include "deck/lib_file.h"

#include <utility>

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

bool starts_with_key_char(string_view s) { return key_char_len(s) != 0; }

// The name of a section on its `.lib` line, from `rest` (after the spaces
// that follow `.lib`): the whole first word, up to a space or a `$` comment.
// So `.lib tt` does not define `tt-lv`, nor `.lib tt-lv` define `tt`. Not
// probed (golden/NOTES.md, "Choices not probed").
string_view section_name(string_view rest) {
    std::size_t len = 0;
    while (len < rest.size()) {
        Char ch = first_char(rest.substr(len));
        if (is_whitespace(ch.code) || ch.code == '$') break;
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

std::size_t count_words(string_view s) {
    std::size_t words = 0;
    bool in_word = false;
    while (!s.empty()) {
        Char ch = first_char(s);
        bool space = is_whitespace(ch.code);
        if (!space && !in_word) ++words;
        in_word = !space;
        s.remove_prefix(ch.len);
    }
    return words;
}

} // namespace

LibFile::LibFile(DecodedText text) : text_(std::move(text)) {
    std::uint32_t number = 0;
    for_each_line(text_.text, [&](std::size_t start, string_view line) {
        SectionLine found;
        found.start = start;
        found.end = start + line.size();
        found.number = number++;
        string_view words = trim_start(line);
        // A word ends where the key characters end: `.endlx` closes nothing
        if (starts_with_ignore_case(words, ".endl") && !starts_with_key_char(words.substr(5))) {
            found.opens = false;
        } else if (starts_with_ignore_case(words, ".lib") && words.size() > 4 &&
                   is_whitespace(first_char(words.substr(4)).code)) {
            // `.lib`, at least one space, then maybe the name of a section
            string_view after_space = words.substr(4 + first_char(words.substr(4)).len);
            found.opens = true;
            found.name = found.end - trim_start(after_space).size();
            found.name_len = section_name(trim_start(after_space)).size();
        } else {
            return;
        }
        lines_.push_back(found);
    });
}

bool LibFile::section(string_view section, std::string& body,
                      std::uint32_t& lines_before) const {
    if (section.empty()) return false;
    string_view text = text_.text;

    bool found = false;
    std::size_t found_start = 0, found_end = 0;
    const SectionLine* open = nullptr; // the line that opened the section we are in
    std::size_t open_body = 0;         // where its text starts
    for (const SectionLine& line : lines_) {
        if (open != nullptr && !line.opens) {
            // An `.endl` line closes it; a later section of the name wins
            found = true;
            found_start = open_body;
            found_end = blank_lines_before(text, line.start, open->end);
            lines_before = open->number;
            open = nullptr;
        } else if (open == nullptr && line.opens) {
            // The whole name, in any letter case
            if (!equals_ignore_case(text.substr(line.name, line.name_len), section)) continue;
            open = &line;
            open_body = line.name + line.name_len;
        }
        // A `.lib` line inside the section is a part of it, and an `.endl`
        // line outside a section closes nothing
    }
    if (!found) return false;
    body.assign(text.substr(found_start, found_end - found_start));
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
        string_view rest = text.substr(line.name, line.end - line.name);
        // One word before any `$` comment, as `blank_section_lines` reads it
        if (line.name_len == 0 || count_words(rest.substr(0, rest.find('$'))) != 1) continue;
        in_section = true;
        string_view name = rest.substr(0, line.name_len);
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
        string_view words = trim_start(line);
        if (!starts_with_ignore_case(words, ".lib")) return;
        string_view rest = words.substr(4);
        if (!starts_with_any(rest, " \t")) return;
        // One word before any `$` comment: the name of a section
        if (count_words(rest.substr(0, rest.find('$'))) != 1) return;
        blanks.emplace_back(start, trim_end(line).size());
    });
    for (const auto& blank : blanks) body.replace(blank.first, blank.second, blank.second, ' ');
}

} // namespace spice
