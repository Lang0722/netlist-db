#include "parse/lib_line.h"

#include "scan/lines.h"
#include "scan/separators.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// Up to and with the `.endl` keyword of the first later line that ends the
// section
bool skip_to_endl(Cursor& c, EndlSearch& search) {
    if (c.offset >= search.none_after) return false;
    std::size_t line = first_later_line(c.rest(), ends_section);
    if (line == kNotFound) {
        search.none_after = c.offset;
        return false;
    }
    c.skip_lines(line);
    skip_spaces(c);
    c.skip(5);
    return true;
}

} // namespace

bool read_section_name(Cursor& c, Span& name) {
    const string_view s = c.rest();
    if (c.starts_with('\'') || c.starts_with('"') || c.starts_with('*')) return false;
    std::size_t len = 0;
    while (len < s.size()) {
        const Char ch = first_char(s.substr(len));
        if (is_whitespace(ch.code) || ch.code == ',' || ch.code == '$') break;
        len += ch.len;
    }
    if (len == 0) return false;
    name = span_at(c, len);
    c.skip(len);
    return true;
}

bool ends_section(string_view text) {
    return starts_with_ignore_case(text, ".endl") && key_char_len(text.substr(5)) == 0;
}

bool is_section_definition(const Cursor& c) {
    Cursor at = c;
    skip_optional_sep(at);
    Cursor next;
    // No words: HSPICE rejects the line (`scripts/hspice_kit/odd_lines`:
    // `ol_lib_bare`, `ol_lib_bare_endl`)
    if (statement_ends(at, next)) return false;
    // (a word in quotes is a file: the call is missing its section)
    Span name;
    if (!read_section_name(at, name)) return false;
    (void)read_trailing_commas(at);
    return statement_ends(at, next);
}

bool read_lib_line(Cursor& c, LibLine& line, EndlSearch& search) {
    // A call: a file and a section (`.lib "file"tt` needs no space after
    // the quote)
    Cursor at = c;
    skip_optional_sep(at);
    Span file;
    Span section;
    if (read_path(at, file)) {
        skip_optional_sep(at);
        if (read_section_name(at, section)) {
            line.is_call = true;
            line.file = text_at(c, file);
            line.section = ascii_lower(text_at(c, section));
            c = at;
            return true;
        }
    }
    // A definition: skipped to its `.endl` and the name after it. Any other
    // line is not taken as one, or it would hide the lines up to the next
    // `.endl`.
    if (!is_section_definition(c)) return false;
    at = c;
    if (!skip_to_endl(at, search)) return false;
    Cursor name = at;
    Span ignored;
    if (read_spaces(name) && read_section_name(name, ignored)) at = name;
    line.is_call = false;
    c = at;
    return true;
}

} // namespace spice
