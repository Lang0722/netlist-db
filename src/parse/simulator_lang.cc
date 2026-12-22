#include "parse/simulator_lang.h"

#include <string>
#include <string_view>
#include <utility>

#include "messages.h"
#include "scan/lines.h"
#include "scan/separators.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// Where the first line of `text` that is `simulator lang=spice` starts, or
// kNotFound: the words in any letter case, spaces and tabs before them and
// around `=`, at least one between `simulator` and `lang`, and any text
// after `spice` once its word ends.
std::size_t back_to_spice(string_view text) {
    auto skip_blanks = [](string_view& s) {
        std::size_t n = s.find_first_not_of(" \t");
        s.remove_prefix(n == kNotFound ? s.size() : n);
    };
    auto eat_word = [](string_view& s, string_view word) {
        if (!starts_with_ignore_case(s, word)) return false;
        s.remove_prefix(word.size());
        return true;
    };
    auto is_spice_line = [&](string_view s) {
        skip_blanks(s);
        if (!eat_word(s, "simulator") || !starts_with_any(s, " \t")) return false;
        skip_blanks(s);
        if (!eat_word(s, "lang")) return false;
        skip_blanks(s);
        if (!eat_word(s, "=")) return false;
        skip_blanks(s);
        return eat_word(s, "spice") && key_char_len(s) == 0;
    };
    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t len = line_len(text.substr(start));
        if (is_spice_line(text.substr(start, len))) return start;
        start += len + 1;
    }
    return kNotFound;
}

} // namespace

bool read_simulator_lang(Cursor& c, Diagnostic& report) {
    Cursor at = c;
    if (!starts_with_ignore_case(at.rest(), "simulator")) return false;
    at.skip(9);
    if (!read_spaces(at) || !starts_with_ignore_case(at.rest(), "lang")) return false;
    at.skip(4);
    skip_spaces(at);
    if (!at.eat('=')) return false;
    skip_spaces(at);
    Span lang_span;
    if (!read_key(at, lang_span)) return false;
    string_view lang = text_at(c, lang_span);
    at = line_end(at);

    if (equals_ignore_case(lang, "spice")) {
        report = messages::non_hspice(
            "`simulator lang=spice` is a Spectre directive, not HSPICE; it is ignored");
    } else {
        // `at` is at the line end of this statement: the lines after it
        // start one byte later
        string_view until = "to the end of the file";
        std::size_t skip = at.rest().size();
        if (at.starts_with('\n')) {
            std::size_t spice_line = back_to_spice(at.rest().substr(1));
            if (spice_line != kNotFound) {
                // stop at the line end before that line, so that the line
                // is the next statement
                skip = spice_line;
                until = "up to the next `simulator lang=spice`";
            }
        }
        at.skip_lines(skip);
        std::string message = "`simulator lang=";
        message.append(lang);
        message.append("` sections (not HSPICE) are not supported; skipped ");
        message.append(until);
        report = messages::unsupported(std::move(message));
    }
    report.pos = c.pos();
    c = at;
    return true;
}

} // namespace spice
