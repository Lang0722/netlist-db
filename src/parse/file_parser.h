// The parse of one file: its text into its statements, level by level.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "spice/parser.h"
#include "spice/tree.h"

namespace spice {

// Receives the include lines of a file, whose files the loader reads on other
// threads while the parse goes on.
class IncludeSink {
  public:
    virtual ~IncludeSink() = default;

    // `.include 'file_name'`, or with `has_section` `.lib 'file_name'
    // section`, ending at `pos`. Returns the index of its result in
    // Deck::includes.
    virtual std::uint32_t request_include(std::string_view file_name, bool has_section,
                                          std::string section, Pos pos) = 0;
};

struct FileParseOptions {
    // A top file: the parse stops at `.end`, and line 1 can be a title
    bool top = false;
    TitleLine title_line = TitleLine::No; // for a top file
    bool skip_prot = false;
    // Above 1 for a `.lib` section, whose lines are counted in its file
    std::uint32_t first_line = 1;
};

// Parses `file.text` into `file.root` and the title and `.end` fields. A
// statement that does not read whole becomes one diagnostic at its start,
// and the parse goes on at the next statement.
void parse_file(SourceFile& file, const FileParseOptions& options, IncludeSink& includes);

} // namespace spice
