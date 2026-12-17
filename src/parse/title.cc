#include "parse/title.h"

#include <string>

#include "command_names.h"
#include "element/element.h"
#include "failure.h"
#include "messages.h"
#include "scan/lines.h"
#include "scan/separators.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// Without its line end
string_view first_line(string_view text) {
    string_view line = text.substr(0, line_len(text));
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    return line;
}

// The dot command (lower case) at the start of `line` when it makes a top
// file a library loaded directly; else empty
std::string library_command(string_view line) {
    std::size_t at = line.find_first_not_of(" \t");
    if (at == kNotFound || line[at] != '.') return "";
    string_view word = line.substr(at + 1);
    std::string command = ascii_lower(word.substr(0, key_run_len(word)));
    string_view canonical = canonical_command(command);
    bool library = is_one_of(canonical, {"subckt", "macro", "lib", "include", "model", "protect"});
    return library ? command : "";
}

} // namespace

bool is_library_line(string_view line) { return !library_command(line).empty(); }

namespace {

// What `mode` (Auto or Yes) does with line 1 of `text`. False when line 1
// has no text.
bool title_line_info(string_view text, TitleLine mode, TitleLineInfo& info) {
    string_view line = first_line(text);
    if (trim_start(line).empty()) return false;
    info.line = Span(0, line.size(), 1);
    info.skipped = true;
    if (mode == TitleLine::Yes) {
        info.message = "line 1 is the title line (title_line = yes), so it is not parsed";
        return true;
    }
    std::string command = library_command(line);
    if (command.empty()) {
        info.message = "line 1 is the title line (HSPICE ignores line 1 of the top file), so it "
                       "is not parsed";
    } else {
        info.skipped = false;
        info.message = "line 1 starts with `." + command +
                       "`, so the file is read as a library and line 1 is parsed";
    }
    return true;
}

// HSPICE ignores a title that is also a well-formed element, which is worth a
// warning. The statement starts at `start` and ends at `rest`.
bool title_is_element(const Cursor& start, string_view line, const Cursor& rest) {
    if (!starts_with_any(line, "RCLVIMQDXEFGHKrclvimqdxefghk")) return false;
    Scope scratch;
    Failure failure;
    Cursor at = start;
    skip_spaces(at);
    if (!read_element_line(at, scratch, failure)) return false;
    // Plain words can read as a MOSFET whose L and W are parameter names:
    // `mux 2 pra 1 com transmission gate`
    for (const Mosfet& m : scratch.mosfets) {
        if (!m.extra_nodes.empty()) return false;
        for (const TextValue& value : m.positional) {
            if (value.value.is_expr()) return false;
        }
    }
    return at.offset >= rest.offset;
}

// TitleLine::NotDot
void read_title_statement(Cursor& c, SourceFile& file) {
    string_view line = trim_end(trim_start(c.rest.substr(0, line_len(c.rest))));
    if (line.empty() || starts_with_any(line, "*$.+")) return;
    Cursor rest = c;
    skip_statement(rest);
    if (title_is_element(c, line, rest)) {
        Diagnostic warning = messages::title_is_element();
        warning.pos = c.pos();
        file.root.diagnostics.push_back(std::move(warning));
    }
    file.title = trimmed_span_between(c, rest);
    c = rest;
}

} // namespace

void read_title(Cursor& c, TitleLine mode, SourceFile& file) {
    if (mode == TitleLine::No) return;
    if (mode == TitleLine::NotDot) {
        read_title_statement(c, file);
        return;
    }
    file.has_title_info = title_line_info(c.rest, mode, file.title_info);
    if (!file.has_title_info || !file.title_info.skipped) return;

    // Start at line 2
    std::size_t line = line_len(c.rest);
    c.skip_lines(line < c.rest.size() ? line + 1 : line);
    // HSPICE rejects a `+` line right after the title line, also after `*`
    // comment lines: one error, and its lines are skipped
    Cursor next = c;
    skip_comment_lines(next);
    if (next.starts_with('+')) {
        Diagnostic error = messages::plus_after_title();
        error.pos = next.pos();
        file.root.diagnostics.push_back(std::move(error));
        skip_statement(next);
        c = next;
    }
}

} // namespace spice
