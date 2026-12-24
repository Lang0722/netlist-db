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
    Cursor c{text, start, 1};
    skip_statement(c);
    const bool after_break = c.offset > start && text[c.offset - 1] == '\n';
    return after_break ? c.offset - 1 : c.offset;
}

void skip_blank(Cursor& c) { c.skip_lines(blank_len(c.rest())); }

bool statement_ends(const Cursor& c, Cursor& next) {
    next = c;
    skip_blank(next);
    if (next.at_end()) return true;
    bool new_line = next.line != c.line || c.at_line_start();
    return new_line && !next.starts_with('+');
}

void skip_statement(Cursor& c) {
    const string_view s = c.rest();
    auto line_after = [&](std::size_t at) {
        at = s.find('\n', at);
        return at == kNotFound ? s.size() : at + 1;
    };
    std::size_t end = line_after(0);
    for (std::size_t at = end; at < s.size();) {
        const LineKind kind = line_kind(s.substr(at));
        if (kind == LineKind::Statement) break;
        at = line_after(at);
        if (kind == LineKind::Plus) end = at;
    }
    c.skip_lines(end);
}

void skip_comment_lines(Cursor& c) {
    const string_view s = c.rest();
    std::size_t at = 0;
    while (at < s.size()) {
        const LineKind kind = line_kind(s.substr(at));
        if (kind != LineKind::Blank && kind != LineKind::Comment) break;
        at = std::min(at + line_len(s.substr(at)) + 1, s.size());
    }
    c.skip_lines(after_spaces(s, at));
}

std::size_t plus_line_after(string_view s) {
    for (std::size_t at = 0; at < s.size(); at += line_len(s.substr(at))) {
        ++at; // the line end
        const LineKind kind = line_kind(s.substr(at));
        if (kind == LineKind::Plus) return after_spaces(s, after_spaces(s, at) + 1);
        if (kind == LineKind::Statement) return kNotFound;
    }
    return kNotFound;
}

bool has_braces(string_view text) {
    bool first_line = true;
    Quotes quotes;
    while (!text.empty()) {
        string_view line = take_line(text);
        bool comment_line = !first_line && starts_with(trim_start(line), '*');
        first_line = false;
        if (comment_line) continue;
        line = line.substr(0, dollar_comment(line, quotes));
        if (line.find_first_of("{}") != kNotFound) return true;
    }
    return false;
}

} // namespace spice
