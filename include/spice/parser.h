// The parser of HSPICE netlists: reads the top files and every file they
// include, each once and in parallel, into the parse tree (tree.h). It never
// fails as a whole: what cannot be read becomes a diagnostic.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "spice/text.h"
#include "spice/tree.h"

namespace spice {

// How line 1 of a top file is read. HSPICE ignores line 1 of the top file
// (the title line), also when it is a dot command. Included files have no
// title line.
enum class TitleLine {
    // As HSPICE, but for a file that starts with `.subckt`, `.macro`, `.lib`,
    // `.inc`, `.include`, `.model`, `.prot` or `.protect`: it is a library
    // loaded directly, and line 1 is parsed.
    Auto,
    Yes, // line 1 is the title and is not parsed
    No,  // line 1 is parsed like the other lines
};

// A `.lib '<path>' <section>` call whose file name (the last part of
// `<path>`) is that of `file` and whose section is `from` loads the section
// `to` instead. Names compare in any letter case. An empty `file` is any
// library. An empty `to` names no section and changes nothing.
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

// A file that is read in place of another, for a deck as it was or as it could
// be: an include finds `path` also when the disk has no such file, and its
// text, or that of its `.lib` section, is the one of the file `text`.
// Everything that the parse says of it names `path`.
struct StandIn {
    std::string path;
    std::string text;
};

struct ParseOptions {
    TitleLine title_line = TitleLine::Auto;
    // The first that matches a call is used; Deck::lib_override_matched
    // tells which matched
    std::vector<LibOverride> lib_overrides;
    unsigned threads = 0; // 0: one per processor
    // Empty: the parser reads every file
    SupplyText supply;
    // Of several for one file the first is read. `supply` is asked before them
    std::vector<StandIn> stand_ins;
};

// A top file of a parse: a whole file, or one `.lib` section of a library read
// for itself (no title line). HSPICE has one. Of several, each is read for
// itself, and the netlist has the statements of all of them in this order: a
// deck of supplies can stand beside a design. The `.alter` runs and the `.if`
// blocks of a top file end with it.
struct TopFile {
    std::string path;
    std::string section; // empty: the whole file
};

// Parses the top files `paths` and the files that they include
Deck parse_deck(const std::vector<std::string>& paths, const ParseOptions& options = {});
// The same, for top files that can be `.lib` sections
Deck parse_top_files(const std::vector<TopFile>& tops, const ParseOptions& options = {});

} // namespace spice
