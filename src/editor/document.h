// A document as an editor needs it: the flat tables of spice/editor.h made
// from the parse of a netlist file and the files it includes, and from its
// Netlists, whose levels are the levels of the tables. The texts are those of
// the parse, which outlives the tables. The rules of an editor (what a word
// names, where it is defined) are in src/language.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "spice/editor.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "text/line_map.h"

namespace spice::editor {

// An element line of a file in a level of the tables
struct ElementAt {
    std::uint32_t start = 0; // of its name
    std::uint32_t level = 0;
    const ElementLine* line = nullptr;
};

// One text of a document, with the tables of its words.
struct File {
    std::string path;
    std::string section; // empty for a whole file
    std::string_view text;
    // Where its joined lines are written, and where each line of `text`
    // starts (places.h)
    TextJoins joins;
    std::vector<std::size_t> line_starts = {0};
    // The lines of the file that the lines of `text` are, when the parser
    // read it without some of them (an included DSPF); null: the same
    const LineMap* lines = nullptr;
    std::uint32_t level = SPICE_NONE;
    std::uint32_t base_line = 0;
    bool has_title = false;
    spice_span title = {0, 0};
    std::vector<spice_site> sites;
    std::vector<spice_statement> statements;
    std::vector<spice_extent> extents;
    std::vector<spice_include_line> includes;
    std::vector<spice_value_site> values;
    // Sorted by start; a file read into two levels has its lines twice
    std::vector<ElementAt> elements;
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

// What a level of the tables is in the Netlists
struct LevelSource {
    const Level* level = nullptr;
    std::size_t netlist = 0;            // the top file whose Netlist holds it
    std::size_t alter = 0;              // in Netlist::alters[alter - 1]; 0: in the first run
    const SubcktDef* subckt = nullptr;  // the definition whose body it is
    const IfBlock* block = nullptr;     // the block of which it is a branch
};

struct Document {
    std::vector<File> files;
    std::vector<spice_level> levels;
    std::vector<LevelSource> sources; // one for each level
    std::vector<spice_def> defs;
    // For each definition of a subckt, its Netlist definition; else null
    std::vector<const SubcktDef*> subckts;
    std::vector<spice_place> globals;
    // The arguments of the `.param` function `f`: `arguments` from
    // `functions[f]` up to `functions[f + 1]`.
    std::vector<spice_span> arguments;
    std::vector<std::uint32_t> functions = {0};
    std::vector<OutlineEntry> outline;
    std::vector<Fault> faults;
};

// The tables of `deck`, whose top file `k` has the Netlist `netlists[k]`.
// `lines`: the files that the parser read without some of their lines.
Document read_document(const Deck& deck, const std::vector<const Netlist*>& netlists,
                       const std::unordered_map<const SourceFile*, LineMap>& lines);

inline spice_span span_of(Span span) { return {span.start, span.len}; }

} // namespace spice::editor
