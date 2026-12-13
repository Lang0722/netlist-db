#include "parse/lib_line.h"

#include "scan/lines.h"
#include "scan/separators.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// Moves over a `.lib <section>` definition: up to and with the `.endl`
// keyword of the first later line whose first word (after spaces) is
// `.endl`, in any letter case. An `.endl` in a comment or in a longer word
// (`.endlx`) does not end the section.
bool skip_to_endl(Cursor& c) {
    string_view s = c.rest;
    std::size_t newline = s.find('\n');
    while (newline != kNotFound) {
        std::size_t line = newline + 1;
        std::size_t at = line;
        while (at < s.size() && (s[at] == ' ' || s[at] == '\t')) ++at;
        string_view text = s.substr(at);
        if (starts_with_ignore_case(text, ".endl") && key_char_len(text.substr(5)) == 0) {
            c.skip_lines(at + 5);
            return true;
        }
        newline = s.find('\n', line);
    }
    return false;
}

} // namespace

bool read_lib_line(Cursor& c, LibLine& line) {
    // A call: a file and a section. (`.lib "file"tt` needs no space after
    // the quote.)
    Cursor at = c;
    Span file;
    Span section;
    if (read_path(at, file)) {
        skip_optional_sep(at);
        if (read_key(at, section)) {
            line.is_call = true;
            line.file = text_at(c, file);
            line.section.clear();
            for (char ch : text_at(c, section)) line.section.push_back(ascii_lower(ch));
            c = at;
            return true;
        }
    }
    // A definition: skipped to its `.endl`, with the name after it
    at = c;
    if (!skip_to_endl(at)) return false;
    Cursor name = at;
    Span ignored;
    if (read_spaces(name) && read_key(name, ignored)) at = name;
    line.is_call = false;
    c = at;
    return true;
}

} // namespace spice
