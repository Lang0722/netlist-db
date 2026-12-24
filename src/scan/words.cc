#include "scan/words.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "scan/lines.h"
#include "scan/number.h"
#include "text/chars.h"
#include "text/command_names.h"

namespace spice {

using std::string_view;

bool read_key(Cursor& c, Span& key) {
    std::size_t len = key_run_len(c.rest());
    if (len == 0) return false;
    key = span_at(c, len);
    c.skip(len);
    return true;
}

bool read_command(Cursor& c, std::string& command) {
    Cursor at = c;
    Span word;
    if (!at.eat('.') || !read_key(at, word)) return false;
    command = command_of(text_at(c, word));
    c = at;
    return true;
}

bool read_name(Cursor& c, Span& name) {
    string_view s = c.rest();
    if (starts_with_any(s, "*$;")) return false;
    // A `$` is a character of a name, but not of one that starts with a
    // digit: there it starts a comment (`1u$ note`).
    bool with_dollar = s.empty() || !is_ascii_digit(s.front());
    std::size_t len = name_run_len(s, with_dollar);
    if (len == 0) return false;
    name = span_at(c, len);
    c.skip(len);
    return true;
}

bool read_number(Cursor& c, double& value) {
    ScannedNumber number;
    if (!scan_number(c.rest(), number) || !std::isfinite(number.value)) return false;
    value = number.value;
    c.skip(number.len);
    return true;
}

bool read_integer(Cursor& c, std::size_t& value) {
    std::size_t len = 0;
    std::size_t number = 0;
    while (len < c.rest().size() && is_ascii_digit(c.rest()[len])) {
        std::size_t digit = static_cast<std::size_t>(c.rest()[len] - '0');
        if (number > (SIZE_MAX - digit) / 10) return false; // too large
        number = number * 10 + digit;
        ++len;
    }
    if (len == 0) return false;
    value = number;
    c.skip(len);
    return true;
}

bool read_quoted(Cursor& c, char q, Span& inside) {
    if (!c.starts_with(q)) return false;
    Cursor start = c;
    start.skip(1);
    string_view s = start.rest();
    const char stops[] = {q, '\n', '\0'};
    std::size_t plus_text = 0; // the text of the next `+` line starts here
    for (std::size_t from = 0;;) {
        const std::size_t at = s.find_first_of(stops, from);
        if (at == kNotFound) return false;
        if (s[at] == q) {
            inside = span_at(start, at);
            c = start;
            c.skip_lines(at + 1);
            return true;
        }
        // a line end: the text goes on only on a `+` line
        if (at >= plus_text) {
            const std::size_t next = plus_line_after(s.substr(at));
            if (next == kNotFound) return false;
            plus_text = at + next;
        }
        from = at + 1;
    }
}

bool find_open_quote(Cursor c, Cursor& quote) {
    while (!statement_ends(c, quote)) {
        c = quote;
        const char first = c.rest().front();
        Span inside;
        if (first != '\'' && first != '"') {
            // A whole word: the `*` in `a*b` starts no comment
            c.skip(std::min(c.rest().find_first_of(" \t\n'\""), c.rest().size()));
        } else if (!read_quoted(c, first, inside)) {
            c.skip(1);
            Cursor next;
            return !statement_ends(c, next);
        }
    }
    return false;
}

bool read_path(Cursor& c, Span& path) {
    if (read_quoted(c, '\'', path) || read_quoted(c, '"', path)) return true;
    string_view s = c.rest();
    std::size_t len = 0;
    while (len < s.size()) {
        Char ch = first_char(s.substr(len));
        if (is_whitespace(ch.code)) break;
        len += ch.len;
    }
    if (len == 0) return false;
    path = span_at(c, len);
    c.skip(len);
    return true;
}

} // namespace spice
