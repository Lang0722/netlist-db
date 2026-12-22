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

// `simulator lang=NAME` and the rest of its line
bool read_lang_line(Cursor& c, string_view& lang) {
    Cursor at = c;
    if (!starts_with_ignore_case(at.rest(), "simulator")) return false;
    at.skip(9);
    if (!read_spaces(at) || !starts_with_ignore_case(at.rest(), "lang")) return false;
    at.skip(4);
    skip_spaces(at);
    if (!at.eat('=')) return false;
    skip_spaces(at);
    Span name;
    if (!read_key(at, name)) return false;
    lang = text_at(at, name);
    c = line_end(at);
    return true;
}

} // namespace

bool read_simulator_lang(Cursor& c, Diagnostic& report) {
    Cursor at = c;
    string_view lang;
    if (!read_lang_line(at, lang)) return false;

    if (equals_ignore_case(lang, "spice")) {
        report = messages::non_hspice(
            "`simulator lang=spice` is a Spectre directive, not HSPICE; it is ignored");
    } else {
        string_view until = "to the end of the file";
        std::size_t skip = at.rest().size();
        std::size_t back = first_later_line(at.rest(), [](string_view text) {
            Cursor line{text, 0, 1};
            string_view name;
            return read_lang_line(line, name) && equals_ignore_case(name, "spice");
        });
        if (back != kNotFound) {
            // up to the line end before that line: the line is the next
            // statement
            skip = back - 1;
            until = "up to the next `simulator lang=spice`";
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
