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
