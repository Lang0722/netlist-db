#include "text/encrypted.h"

#include <cstddef>

#include "text/chars.h"
#include "text/command_names.h"

namespace spice {

namespace {

using std::string_view;

// The start of the line after the one that holds `at`, or the end of the text
std::size_t next_line(string_view text, std::size_t at) {
    const std::size_t newline = text.find('\n', at);
    return newline == kNotFound ? text.size() : newline + 1;
}

// The letters, digits and `_` from `at` on
string_view word_at(string_view text, std::size_t at) {
    std::size_t end = at;
    while (end < text.size() &&
           (is_ascii_letter(text[end]) || is_ascii_digit(text[end]) || text[end] == '_')) {
        ++end;
    }
    return text.substr(at, end - at);
}

// The command of the line that starts at `line`, when it is one that can come
// after encrypted lines; else an empty string. A word of one or two letters is
// none (`.op`): encrypted text can have such a line by chance.
std::string command_at(string_view text, std::size_t line) {
    const std::size_t dot = after_spaces(text, line);
    if (dot == text.size() || text[dot] != '.') return "";
    const string_view word = word_at(text, dot + 1);
    const std::size_t end = dot + 1 + word.size();
    if (word.size() < 3 || (end < text.size() && !is_space(text[end]) && text[end] != '\n')) {
        return "";
    }
    const std::string command = command_of(word);
    const bool is_one =
        is_one_of(command, {"protect", "unprot", "ends",  "eom",    "endl",   "end",   "subckt",
                            "macro",   "model",  "lib",   "param",  "option", "data",  "include",
                            "global",  "if",     "else",  "elseif", "endif",  "alter", "temp",
                            "tran",    "print",  "probe", "measure"});
    return is_one ? command : "";
}

// Where the encrypted lines end that start at `from`, the start of a line.
// `in_region`: they are inside a plain `.prot` region, whose `.unprot` line can
// be below them.
std::size_t encrypted_end(string_view text, std::size_t from, bool in_region) {
    std::size_t first = kNotFound; // the first command
    for (std::size_t line = from; line < text.size(); line = next_line(text, line)) {
        const std::string command = command_at(text, line);
        if (command.empty()) continue;
        if (command == "unprot") return line;
        if (first == kNotFound) first = line;
        // A `.unprot` line that comes later belongs to another `.prot` line
        if (in_region || command == "protect") break;
    }
    return first == kNotFound ? text.size() : first;
}

} // namespace

bool names_encryption(string_view word) {
    return is_one_of(word, {"freelib", "custom", "ddl1", "ddl2"});
}

void blank_encrypted_lines(std::string& text) {
    bool in_region = false; // a plain `.prot` line is above, with no `.unprot` after it
    std::size_t dot = text.find('.');
    while (dot != kNotFound) {
        std::size_t next = dot + 1;
        const char letter = next < text.size() ? ascii_lower(text[next]) : ' ';
        if (letter == 'p' || letter == 'u') {
            const std::string command = command_of(word_at(text, next));
            const std::size_t before = text.find_last_not_of(" \t", dot == 0 ? 0 : dot - 1);
            const bool starts_line = dot == 0 || before == kNotFound || text[before] == '\n';
            if (starts_line && command == "unprot") {
                in_region = false;
            } else if (starts_line && command == "protect") {
                const std::size_t after = next + word_at(text, next).size();
                next = next_line(text, after);
                if (names_encryption(word_at(text, after_spaces(text, after)))) {
                    const std::size_t end = encrypted_end(text, next, in_region);
                    for (; next < end; ++next) {
                        if (text[next] != '\n' && text[next] != '\r') text[next] = ' ';
                    }
                } else {
                    in_region = true;
                }
            }
        }
        dot = text.find('.', next);
    }
}

bool is_binary(string_view bytes) {
    // Text has hardly any control characters but tabs and line ends. In
    // encrypted bytes, one of nine is another one.
    const string_view start = bytes.substr(0, 4096);
    std::size_t controls = 0;
    for (const char c : start) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte == 0x7F || (byte < 0x20 && (byte < '\t' || byte > '\r'))) ++controls;
    }
    return controls > 4 + start.size() / 50;
}

} // namespace spice
