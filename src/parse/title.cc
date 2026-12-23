#include "parse/title.h"

#include <string>

#include "messages.h"
#include "scan/lines.h"
#include "scan/separators.h"
#include "text/chars.h"
#include "text/command_names.h"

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

void read_title(Cursor& c, TitleLine mode, SourceFile& file) {
    const string_view first = first_line(c.rest());
    if (mode == TitleLine::No || trim_start(first).empty()) return;
    file.has_title_info = true;
    TitleLineInfo& info = file.title_info;
    info.line = Span(0, first.size(), 1);
    if (mode == TitleLine::Yes) {
        info.message = "line 1 is the title line (title_line = yes), so it is not parsed";
    } else if (const std::string command = library_command(first); !command.empty()) {
        info.message = "line 1 starts with `." + command +
                       "`, so the file is read as a library and line 1 is parsed";
        return;
    } else {
        info.message = "line 1 is the title line (HSPICE ignores line 1 of the top file), so it "
                       "is not parsed";
    }
    info.skipped = true;

    // Start at line 2
    std::size_t line = line_len(c.rest());
    c.skip_lines(line < c.rest().size() ? line + 1 : line);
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
