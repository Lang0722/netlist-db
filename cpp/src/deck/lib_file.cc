#include "deck/lib_file.h"

#include <utility>

#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

constexpr std::size_t kNone = string_view::npos;

// Calls `visit(start, line)` for each line of `text`: where it starts, and
// its text with its line break.
template <class Visit>
void for_each_line(string_view text, Visit visit) {
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t newline = text.find('\n', start);
        std::size_t end = newline == kNone ? text.size() : newline + 1;
        visit(start, text.substr(start, end - start));
        start = end;
    }
}

bool starts_with_key_char(string_view s) { return key_char_len(s) != 0; }
bool ends_with_key_char(string_view s) {
    if (s.empty()) return false;
    Char last = last_char(s);
    return key_char_len(s.substr(s.size() - last.len)) != 0;
}

// Where the run of blank lines that ends at byte `at` of `text` (the start
// of a line) starts. The run does not pass `floor`, the start of an
// earlier line.
std::size_t blank_lines_before(string_view text, std::size_t at, std::size_t floor) {
    while (at > floor) {
        // the line before `at`: it starts after the line break before its own
        std::size_t newline = text.substr(0, at - 1).rfind('\n');
        std::size_t line = newline == kNone ? 0 : newline + 1;
        if (!trim_start(text.substr(line, at - line)).empty()) break;
        at = line;
    }
    return at;
}

// The number of words of `s`, with white space between them.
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
        // (a word ends where the key characters end: `.endlx` closes nothing)
        if (starts_with_ignore_case(words, ".endl") && !starts_with_key_char(words.substr(5))) {
            found.opens = false;
        } else if (starts_with_ignore_case(words, ".lib") && words.size() > 4 &&
                   is_whitespace(first_char(words.substr(4)).code)) {
            // `.lib`, at least one space, and the text that can start with
            // the name of a section
            string_view after_space = words.substr(4 + first_char(words.substr(4)).len);
            found.opens = true;
            found.name = found.end - trim_start(after_space).size();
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
    bool last_is_word = ends_with_key_char(section);

    bool found = false;
    std::size_t found_start = 0, found_end = 0;
    const SectionLine* open = nullptr; // the line that opened the section we are in
    std::size_t open_body = 0;         // where its text starts
    for (const SectionLine& line : lines_) {
        if (open != nullptr && !line.opens) {
            // an `.endl` line closes the section
            found = true;
            found_start = open_body;
            found_end = blank_lines_before(text, line.start, open->end);
            lines_before = open->number;
            open = nullptr;
        } else if (open == nullptr && line.opens) {
            // `section` at a word boundary: a word ends after it, or, when
            // `section` does not end with a word character, a word starts
            string_view name = text.substr(line.name, line.end - line.name);
            if (!starts_with_ignore_case(name, section)) continue;
            string_view after = name.substr(section.size());
            if (last_is_word == starts_with_key_char(after)) continue;
            open = &line;
            open_body = line.end - after.size();
        }
        // A `.lib` line inside the section is a part of it, and an `.endl`
        // line outside a section closes nothing.
    }
    if (!found) return false;
    body.assign(text.substr(found_start, found_end - found_start));
    return true;
}

void blank_section_lines(std::string& body) {
    // (the lines are found first: `body` changes under a string_view)
    std::vector<std::pair<std::size_t, std::size_t>> blanks; // start, length
    for_each_line(body, [&](std::size_t start, string_view line) {
        string_view words = trim_start(line);
        if (!starts_with_ignore_case(words, ".lib")) return;
        string_view rest = words.substr(4);
        if (!starts_with_any(rest, " \t")) return;
        // one word before any `$` comment: the name of a section
        if (count_words(rest.substr(0, rest.find('$'))) != 1) return;
        blanks.emplace_back(start, trim_end(line).size());
    });
    for (const auto& blank : blanks) body.replace(blank.first, blank.second, blank.second, ' ');
}

} // namespace spice
