#include "parse/blocks.h"

#include <algorithm>
#include <limits>
#include <string>

#include "parse/lib_line.h"
#include "parse/prot.h"
#include "scan/lines.h"
#include "scan/separators.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// Text the parse does not read, so `Blocks::scan` must not take its `.end`,
// `.subckt` or `.ends` lines as statements: a `.prot` region when
// `skip_prot` (to `.unprot` or the end of the text), else a `.prot freelib`
// block, or a `.lib <section>` definition (to `.endl`). `after` is after the
// keyword of `command`, and `next` after the text.
bool unparsed_text(const Cursor& after, string_view command, bool skip_prot, EndlSearch& search,
                   Cursor& next) {
    if (command == "protect") {
        if (!skip_prot) {
            Diagnostic report;
            next = after;
            return skip_encrypted_block(next, report);
        }
        std::uint32_t last_line = 0;
        if (!find_unprot(after, next, last_line)) {
            next = after;
            next.skip_lines(after.rest().size());
        }
        return true;
    }
    if (command == "lib") {
        LibLine line;
        Cursor at = after;
        skip_optional_sep(at);
        if (!read_lib_line(at, line, search) || line.is_call) return false;
        skip_statement(at);
        next = at;
        return true;
    }
    return false;
}

} // namespace

void Blocks::scan() {
    scanned_ = true;
    std::vector<std::size_t> open; // the opening lines not closed yet
    long level = 0;
    EndlSearch endl_search;
    Cursor at = file_;
    skip_blank(at);
    while (!at.at_end()) {
        const Cursor start = at;
        Cursor after = at; // after the keyword
        std::string command;
        read_command(after, command);
        if (unparsed_text(after, command, skip_prot_, endl_search, at)) {
            skip_blank(at);
            continue;
        }
        // Every `.end` line ends a top file, as in the parse
        if (top_ && command == "end") {
            has_end_ = true;
            end_ = start;
            break;
        }
        at = start;
        skip_statement(at);
        const bool opens = command == "subckt" || command == "macro";
        if (opens || command == "ends" || command == "eom") {
            if (opens) {
                ++level;
                open.push_back(lines_.size());
            } else {
                --level;
                if (!open.empty()) {
                    lines_[open.back()].close = lines_.size();
                    open.pop_back();
                }
            }
            Line line;
            Span name;
            if (read_spaces(after) && read_name(after, name)) line.name = text_at(start, name);
            line.start = start.offset;
            line.after = at;
            line.level = level;
            lines_.push_back(line);
        }
        skip_blank(at);
    }
    min_level_.resize(lines_.size());
    long low = std::numeric_limits<long>::max();
    for (std::size_t k = lines_.size(); k-- > 0;) {
        low = std::min(low, lines_[k].level);
        min_level_[k] = low;
    }
}

std::size_t Blocks::line_at(const Cursor& c) const {
    auto it = std::lower_bound(
        lines_.begin(), lines_.end(), c.offset,
        [](const Line& line, std::size_t offset) { return line.start < offset; });
    if (it == lines_.end() || it->start != c.offset) return kNoLine;
    return static_cast<std::size_t>(it - lines_.begin());
}

bool Blocks::ends_own_subckt(std::size_t opening, std::size_t closing,
                             const std::vector<OpenBody>& bodies) const {
    if (bodies.empty()) return true;
    const Line& close = lines_[closing];
    if (!close.name.empty()) {
        if (equals_ignore_case(close.name, lines_[opening].name)) return true;
        if (equals_ignore_case(close.name, bodies.back().name)) return false;
    }
    // The level after `close` is the level before the failed line; the open
    // bodies close when the level goes one lower for each
    long target = close.level - static_cast<long>(bodies.size());
    return closing + 1 < min_level_.size() && min_level_[closing + 1] <= target;
}

Cursor Blocks::skip(const Cursor& c, const std::vector<OpenBody>& bodies) {
    if (!scanned_) scan();
    std::size_t opening = line_at(c);
    std::size_t closing = opening == kNoLine ? kNoLine : lines_[opening].close;
    if (closing != kNoLine && ends_own_subckt(opening, closing, bodies)) {
        return lines_[closing].after;
    }
    Cursor next = c;
    skip_statement(next);
    return next;
}

Cursor Blocks::skip_nested(const Cursor& c) {
    if (!scanned_) scan();
    Cursor end_of_text = c;
    end_of_text.skip_lines(c.rest().size());

    std::size_t opening = line_at(c);
    Cursor next = end_of_text;
    if (opening != kNoLine && lines_[opening].close != kNoLine) {
        next = lines_[lines_[opening].close].after;
    } else if (has_end_) {
        next = end_;
    }
    // Never a jump back: it would read the same lines again and again
    return next.offset > c.offset ? next : end_of_text;
}

} // namespace spice
