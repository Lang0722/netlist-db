#include "scan/lines.h"

#include <algorithm>

#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

bool is_comment_start(string_view s, std::size_t at) {
    return at < s.size() && (s[at] == '*' || s[at] == '$');
}

// The line end (or end of text) when a comment starts at `at`, else `at`
std::size_t after_comment(string_view s, std::size_t at) {
    if (!is_comment_start(s, at)) return at;
    std::size_t newline = s.find('\n', at);
    return newline == kNotFound ? s.size() : newline;
}

std::size_t blank_len(string_view s) {
    std::size_t at = 0;
    for (;;) {
        at = after_comment(s, after_spaces(s, at));
        if (at >= s.size() || s[at] != '\n') return at;
        ++at;
        // `+` lines with only a comment, each with its line end (or the
        // end of the text)
        for (;;) {
            std::size_t plus = after_spaces(s, at);
            if (plus >= s.size() || s[plus] != '+') break;
            std::size_t end = after_comment(s, after_spaces(s, plus + 1));
            if (end == s.size()) {
                at = end;
            } else if (s[end] == '\n') {
                at = end + 1;
            } else {
                break;
            }
        }
    }
}

} // namespace

LineKind line_kind(string_view line) {
    const std::size_t at = after_spaces(line, 0);
    if (at == line.size() || line[at] == '\n') return LineKind::Blank;
    if (is_comment_start(line, at)) return LineKind::Comment;
    return line[at] == '+' ? LineKind::Plus : LineKind::Statement;
}

std::size_t statement_start(string_view text, std::size_t at) {
    std::size_t end = std::min(at, text.size());
    for (;;) {
        const std::size_t newline = text.substr(0, end).rfind('\n');
        const std::size_t start = newline == kNotFound ? 0 : newline + 1;
        if (start == 0 || line_kind(text.substr(start)) == LineKind::Statement) return start;
        end = newline;
    }
}

std::size_t statement_end(string_view text, std::size_t start) {
    Cursor c{text.substr(start), start, 1};
    skip_statement(c);
    const bool after_break = c.offset > start && text[c.offset - 1] == '\n';
    return after_break ? c.offset - 1 : c.offset;
}

void skip_blank(Cursor& c) { c.skip_lines(blank_len(c.rest)); }

bool statement_ends(const Cursor& c, Cursor& next) {
    next = c;
    skip_blank(next);
    if (next.at_end()) return true;
    bool new_line = next.line != c.line || c.at_line_start();
    return new_line && !next.starts_with('+');
}

void skip_statement(Cursor& c) {
    string_view s = c.rest;
    // The start of the line after `from`, or kNotFound on the last line
    auto next_line = [&](std::size_t from) {
        std::size_t newline = s.find('\n', from);
        return newline == kNotFound ? kNotFound : newline + 1;
    };
    // The start of the line after the statement so far
    std::size_t line_start = next_line(0);
    while (line_start != kNotFound) {
        std::size_t at = line_start;
        bool continued = false;
        for (;;) {
            at = after_spaces(s, at);
            if (at < s.size() && s[at] == '+') {
                line_start = next_line(at);
                continued = true;
                break;
            }
            // An empty or comment line: look further
            if (at < s.size() && s[at] == '\n') {
                ++at;
            } else if (is_comment_start(s, at) && next_line(at) != kNotFound) {
                at = next_line(at);
            } else {
                break;
            }
        }
        if (!continued) {
            c.skip_lines(line_start);
            return;
        }
    }
    c.skip_lines(s.size());
}

void skip_comment_lines(Cursor& c) {
    string_view s = c.rest;
    std::size_t at = 0;
    for (;;) {
        at = after_spaces(s, at);
        bool skip_line = at < s.size() && (s[at] == '*' || s[at] == '$' || s[at] == '\n');
        if (!skip_line) break;
        std::size_t newline = s.find('\n', at);
        if (newline == kNotFound) {
            at = s.size();
            break;
        }
        at = newline + 1;
    }
    c.skip_lines(at);
}

std::size_t plus_line_after(string_view s) {
    std::size_t at = 0;
    while (at < s.size() && s[at] == '\n') {
        at = after_spaces(s, at + 1);
        if (at >= s.size()) return kNotFound;
        if (s[at] == '+') return after_spaces(s, at + 1);
        if (s[at] == '*' || s[at] == '$') {
            at = s.find('\n', at);
            if (at == kNotFound) return kNotFound;
        } else if (s[at] != '\n') {
            return kNotFound;
        }
    }
    return kNotFound;
}

bool has_braces(string_view text) {
    bool first_line = true;
    bool in_quote = false;
    while (!text.empty()) {
        string_view line = take_line(text);
        bool comment_line = !first_line && starts_with(trim_start(line), '*');
        first_line = false;
        if (comment_line) continue;
        line = line.substr(0, dollar_comment(line, in_quote));
        if (line.find_first_of("{}") != kNotFound) return true;
    }
    return false;
}

} // namespace spice
