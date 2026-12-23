#include "parse/unread_block.h"

#include "element/element.h"
#include "scan/lines.h"
#include "text/chars.h"

namespace spice {

bool opens_unread_block(std::string_view command) {
    return command == "variation" || command == "design_exploration" || command == "control";
}

std::string closing_command(std::string_view command) {
    return command == "control" ? "endc" : "end_" + std::string(command);
}

bool find_block_end(const Cursor& c, std::string_view command, Cursor& next) {
    const std::string close = closing_command(command);
    std::size_t line = first_later_line(c.rest(), [&](std::string_view text) {
        if (!starts_with(text, '.')) return false;
        std::string_view word = text.substr(1);
        return equals_ignore_case(word.substr(0, key_run_len(word)), close);
    });
    next = c;
    if (line == kNotFound) {
        next.skip_lines(c.rest().size());
    } else {
        next.skip_lines(line);
        skip_statement(next);
    }
    return line != kNotFound;
}

bool has_lone_words_only(const Cursor& c, const Cursor& next) {
    Cursor at = c;
    skip_statement(at); // the rest of the line that opens the block
    skip_blank(at);
    Span word;
    while (!at.starts_with('.') && read_lone_word(at, word)) skip_blank(at);
    skip_statement(at); // the closing line, if each line before it is one word
    return at.offset == next.offset;
}

} // namespace spice
