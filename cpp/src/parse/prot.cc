#include "parse/prot.h"

#include <string>

#include "command_names.h"
#include "messages.h"
#include "scan/lines.h"
#include "scan/separators.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// The offset of the first line after the first line break of `s` that
// starts, after spaces, with `.unprot` or one of its short forms, or
// kNotFound.
std::size_t unprot_line(string_view s) {
    std::size_t newline = s.find('\n');
    while (newline != kNotFound) {
        std::size_t line = newline + 1;
        std::size_t at = line;
        while (at < s.size() && (s[at] == ' ' || s[at] == '\t')) ++at;
        if (at < s.size() && s[at] == '.') {
            string_view word = s.substr(at + 1);
            word = word.substr(0, key_run_len(word));
            std::string lower;
            for (char ch : word) lower.push_back(ascii_lower(ch));
            if (canonical_command(lower) == "unprot") return line;
        }
        newline = s.find('\n', line);
    }
    return kNotFound;
}

} // namespace

bool find_unprot(const Cursor& c, Cursor& next, std::uint32_t& last_line) {
    std::size_t line = unprot_line(c.rest);
    if (line == kNotFound) return false;
    Cursor at = c;
    at.skip_lines(line);
    skip_spaces(at);
    last_line = at.line;
    skip_statement(at);
    skip_blank(at);
    next = at;
    return true;
}

bool skip_encrypted_block(Cursor& c, Diagnostic& report) {
    Cursor at = c;
    Span word;
    if (!read_spaces(at) || !read_key(at, word)) return false;
    if (!equals_ignore_case(text_at(c, word), "freelib")) return false;
    at = line_end(at);
    std::size_t line = unprot_line(at.rest);
    if (line == kNotFound) {
        report = messages::missing_unprot();
        at.skip_lines(at.rest.size());
    } else {
        // stop at the line break before `.unprot`, which is then parsed as
        // usual
        std::size_t end = line - 1;
        std::size_t lines = 0;
        for (char ch : at.rest.substr(0, end)) {
            if (ch == '\n') ++lines;
        }
        report = messages::encrypted(lines);
        at.skip_lines(end);
    }
    report.pos = c.pos();
    c = at;
    return true;
}

} // namespace spice
