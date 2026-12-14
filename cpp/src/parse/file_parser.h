// The parse of one file: its text into its statements, level by level.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "spice/parser.h"
#include "spice/tree.h"

namespace spice {

// Where the parser of a file sends the include lines that it finds. The
// loader of the deck (deck/loader.cc) reads the named files, on other
// threads, while this file is parsed.
class IncludeSink {
  public:
    virtual ~IncludeSink() = default;

    // An `.include 'file_name'` line, or, with `has_section`, a
    // `.lib 'file_name' section` line, at `pos` (the end of the line).
    // Returns the index of its result in Deck::includes.
    virtual std::uint32_t request_include(std::string_view file_name, bool has_section,
                                          std::string section, Pos pos) = 0;
};

struct FileParseOptions {
    // A top file: the parse stops at `.end`, and line 1 can be a title.
    bool top = false;
    TitleLine title_line = TitleLine::No; // for a top file
    bool skip_prot = false;               // ParseOptions::skip_prot
    // The line number of the first line of the text: after 1 for a `.lib`
    // section, whose lines are counted in its file.
    std::uint32_t first_line = 1;
};

// Parses `file.text` into `file.root` (and the title and `.end` fields of
// `file`). It never fails: a statement that does not read, or that reads
// only a part of its lines, becomes one diagnostic at the start of that
// statement, and the parse goes on at the next statement.
void parse_file(SourceFile& file, const FileParseOptions& options, IncludeSink& includes);

} // namespace spice
