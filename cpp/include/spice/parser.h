// The parser of HSPICE netlists.
//
//     spice::Deck deck = spice::parse_deck({"top.sp"});
//
// reads the top files and every file that they include, each one once,
// into the parse tree (see tree.h). Files are read in parallel.
//
// The parse never fails as a whole: a file that cannot be read and a
// statement that does not read become diagnostics in the tree, and
// everything else is still there.
#pragma once

#include <string>
#include <vector>

#include "spice/tree.h"

namespace spice {

// How line 1 of a top file is read. HSPICE ignores line 1 of the top file
// (the title line), also when it is a dot command. Included files never
// have a title line.
enum class TitleLine {
    // Line 1 is the title (with its `+` lines), unless it is blank, a
    // comment, a `+` line or a dot command. Its text goes to
    // SourceFile::title, and a title that is also a well-formed element
    // gives a TitleIsElement warning. So a file that starts with a dot
    // command reads all its statements.
    NotDot,
    // Line 1 is the title line, unless it starts with `.subckt`, `.macro`,
    // `.lib`, `.inc`, `.include`, `.model`, `.prot` or `.protect`: such a
    // file is a library that is loaded directly, and line 1 is parsed.
    Auto,
    // Line 1 is the title line: it is not parsed.
    Yes,
    // Line 1 is parsed like the other lines.
    No,
};

// One `.lib` section override: a `.lib '<path>' <section>` call whose file
// name (the last part of `<path>`) is the file name of `file`, and whose
// section is `from`, loads the section `to` instead. Names are compared in
// any letter case. Every other call keeps its section.
struct LibOverride {
    std::string file;
    std::string from;
    std::string to;
};

struct ParseOptions {
    TitleLine title_line = TitleLine::NotDot;
    // When more than one override matches a call, the first one is used.
    // Deck::lib_override_matched tells which ones matched a call.
    std::vector<LibOverride> lib_overrides;
    // false: a plain `.prot` region is read as usual (HSPICE uses the
    // definitions in it), and only a `.prot freelib` block, which HSPICE
    // alone can read, is skipped with a warning. true: the text of every
    // `.prot` region is skipped, and Scope::protected_regions has its lines.
    bool skip_prot = false;
    // The number of threads that read and parse files; 0: one for each
    // processor.
    unsigned threads = 0;
};

// Parses the top files `paths` and the files that they include.
Deck parse_deck(const std::vector<std::string>& paths, const ParseOptions& options = {});

} // namespace spice
