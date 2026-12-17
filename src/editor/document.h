// A document as an editor needs it: the parse of a netlist file and the
// files it includes, kept as the flat tables of spice/editor.h rather than
// the parse tree, which is several times the text. The rules of an editor
// (what a word names, where it is defined) are in the language server.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "spice/editor.h"
#include "spice/parser.h"

namespace spice::editor {

// One text of a document, with the tables of its words.
struct File {
    std::string path;
    std::string section; // empty for a whole file
    std::string text;
    // Where its joined lines are written, and where each line of `text`
    // starts (places.h)
    TextJoins joins;
    std::vector<std::size_t> line_starts = {0};
    std::uint32_t level = SPICE_NONE;
    std::uint32_t base_line = 0;
    bool has_title = false;
    spice_span title = {0, 0};
    std::vector<spice_site> sites;
    std::vector<spice_statement> statements;
    std::vector<spice_extent> extents;
    std::vector<spice_include_line> includes;
    std::vector<spice_value_site> values;
};

// An entry of the outline (spice_symbol), its places as bytes of its file
struct OutlineEntry {
    spice_symbol_kind kind = SPICE_SYMBOL_DEVICE;
    std::uint32_t parent = SPICE_NONE;
    std::uint32_t file = 0;
    std::string name;
    std::string detail;
    spice_span range = {0, 0};
    spice_span selection = {0, 0};
};

// A diagnostic with the text that it is about.
struct Fault {
    std::uint32_t file = 0;
    bool warning = false;
    std::size_t start = 0;
    std::size_t end = 0;
    std::string message;
};

struct Document {
    std::vector<File> files;
    std::vector<spice_level> levels;
    std::vector<spice_def> defs;
    std::vector<spice_place> globals;
    // The arguments of the `.param` function `f`: `arguments` from
    // `functions[f]` up to `functions[f + 1]`.
    std::vector<spice_span> arguments;
    std::vector<std::uint32_t> functions = {0};
    std::vector<OutlineEntry> outline;
    std::vector<Fault> faults;
};

struct Options {
    std::string path;
    // The `.lib` sections of the document that are parsed for themselves.
    std::vector<std::string> sections;
    SupplyText supply;
};

// Never fails: a file that cannot be read is a fault of the document.
Document load(const Options& options);

inline spice_span span_of(Span span) { return {span.start, span.len}; }

} // namespace spice::editor
