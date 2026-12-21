// The parser of HSPICE netlists: reads the top files and every file they
// include, each once and in parallel, into the parse tree (tree.h). It never
// fails as a whole: what cannot be read becomes a diagnostic.
#pragma once

#include <functional>
#include <initializer_list>
#include <string>
#include <vector>

#include "spice/text.h"
#include "spice/tree.h"

namespace spice {

// How line 1 of a top file is read. HSPICE ignores line 1 of the top file
// (the title line), also when it is a dot command. Included files have no
// title line.
enum class TitleLine {
    // Line 1 (with its `+` lines) is the title, going to SourceFile::title,
    // unless it is blank, a comment, a `+` line or a dot command. A title
    // that is also a well-formed element gives a TitleIsElement warning.
    NotDot,
    // Line 1 is the title, unless it starts with `.subckt`, `.macro`, `.lib`,
    // `.inc`, `.include`, `.model`, `.prot` or `.protect` (a library loaded
    // directly): then it is parsed.
    Auto,
    Yes, // line 1 is the title and is not parsed
    No,  // line 1 is parsed like the other lines
};

// A `.lib '<path>' <section>` call whose file name (the last part of
// `<path>`) is that of `file` and whose section is `from` loads the section
// `to` instead. Names compare in any letter case.
struct LibOverride {
    std::string file;
    std::string from;
    std::string to;
};

// A text that the caller gives in place of a file
struct SuppliedText {
    // As `decode_text` gives it: its `\` lines are joined already
    DecodedText text;
    // Not empty: why the file cannot be read
    std::string error;
};

// Sets `supplied` for the file `path` and returns true, or returns false to
// let the parser read the file. Asked for each top file and each include that
// is not a `.lib` section (the include must still name a regular file on
// disk), from several parse threads at once. Positions in the parse are those
// of the supplied text.
using SupplyText = std::function<bool(const std::string& path, SuppliedText& supplied)>;

struct ParseOptions {
    TitleLine title_line = TitleLine::NotDot;
    // The first that matches a call is used; Deck::lib_override_matched
    // tells which matched
    std::vector<LibOverride> lib_overrides;
    // false: a plain `.prot` region is read (HSPICE uses its definitions)
    // and only a `.prot freelib` block is skipped, with a warning. true:
    // every `.prot` region is skipped, and Scope::protected_regions has it.
    bool skip_prot = false;
    unsigned threads = 0; // 0: one per processor
    // Empty: the parser reads every file
    SupplyText supply;
};

// A top file of a parse: a whole file, or one `.lib` section of a library read
// for itself (no title line)
struct TopFile {
    std::string path;
    std::string section; // empty: the whole file
};

// Parses the top files `paths` and the files that they include
Deck parse_deck(const std::vector<std::string>& paths, const ParseOptions& options = {});
// The same, for top files that can be `.lib` sections
Deck parse_deck(const std::vector<TopFile>& tops, const ParseOptions& options = {});

// The same for a list in braces. `parse_deck({"a.sp", "b.sp"})` matches both
// vectors above (two `const char*` are also the iterators of a range), and a
// list parameter wins over both. The list of `TopFile` keeps
// `parse_deck({{"a.sp", "tt"}})` ambiguous, as it was: else it would read
// the two texts as the iterators of one path.
Deck parse_deck(std::initializer_list<std::string> paths, const ParseOptions& options = {});
Deck parse_deck(std::initializer_list<TopFile> tops, const ParseOptions& options = {});

} // namespace spice
