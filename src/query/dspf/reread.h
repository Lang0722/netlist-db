// The lines of an included DSPF, read again from the file when a query
// needs them (files.h): the parasitic pins on a set of nodes (the
// physical view of a net), the block of a node that only parasitic lines
// name, a parasitic element by its name, and lines of the file for
// `subckt_text`. Each read streams the blocks of the definition from the
// file, a block at a time, and keeps only what it looks for; the file
// must be the one that the load read.
//
// A definition can have more than one included DSPF (`included_dspf` in
// files.h says which one gives its nets): the reads here read all of
// them, in the order of the load.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/dspf/files.h"
#include "query/model.h"
#include "query/name_set.h"

namespace spice::query::dspf {

// The pin of a parasitic line on a node
struct ParasiticPin {
    std::uint32_t line = 0; // of the file
    std::uint32_t pin = 0;  // from 0
    std::string element;    // as written
    ElemKind kind = ElemKind::Resistor;
    std::string node; // as written
};

// What the parasitic lines of a definition say of a node name
struct NodeFacts {
    // The first block that holds the node: its index in the DSPF of the
    // definition (`included_dspf`)
    bool has_block = false;
    std::uint32_t block = 0;
    // A parasitic line has a pin on it
    bool touched = false;
    // Its spelling on the first parasitic line that names it; empty when
    // none does
    std::string spelled;
    // The names (in their first spelling) of the nodes of the parasitic
    // lines that are close to it, for a "not found" answer
    std::vector<std::string> close;
};

// A parasitic line looked for by its element name
struct NamedLine {
    // The DSPF of the line; null when no parasitic line has the name
    const IncludedDspf* dspf = nullptr;
    std::uint32_t line = 0; // of the file
    RcLetter letter = RcLetter::R;
    std::string statement; // the line with its `+` lines
    // With no such line: the close element names of the parasitic lines
    // (as written), for a "not found" answer
    std::vector<std::string> close;
};

// Adds to `nodes` the nodes of the block `block` of `dspf`: its records
// and the nodes that its parasitic lines join to them, without ground
// unless the block is that of ground. A block over the size that the
// load holds is an error: its lines are not listed.
bool block_nodes(const IncludedDspf& dspf, std::uint32_t block, NameSet& nodes, QueryError& error);

// Sets `pins` to the parasitic pins of the definition `def` on the nodes
// `nodes`, in the order of the lines, from every DSPF of the definition
// (a coupling capacitor of another block, or of another file, can be on a
// node of the net).
//
// The bound: the list holds every pin, because the total of the answer
// counts them and a page of the pins merged with the device pins can
// start anywhere. That is at most two pins for each parasitic line of the
// files on the nodes: for the block of the net, at most the lines that
// fit the block limit (`kBlockLimit`; a block over it is not read again,
// see `block_nodes`), and for the other blocks their lines on those nodes
// (coupling capacitors). A pin holds the names of the element and of the
// node: about 100 bytes, so 40 MB for a net of 200,000 parasitic lines.
bool parasitic_pins(const Database& db, DefId def, const NameSet& nodes,
                    std::vector<ParasiticPin>& pins, QueryError& error);

// Sets `facts` to what the parasitic lines of the definition `def` say of
// the node `asked` (any letter case). The read stops once the block and a
// pin are found (the close names are then not needed).
bool node_facts(const Database& db, DefId def, std::string_view asked, NodeFacts& facts,
                QueryError& error);

// Sets `found` to the first parasitic line of the definition `def` whose
// element is named `name` (any letter case); with none, to the close
// element names of its parasitic lines.
bool parasitic_named(const Database& db, DefId def, std::string_view name, NamedLine& found,
                     QueryError& error);

// Sets `lines` to the lines `first` to `last` (from 1, both in the file)
// of the included DSPF `file` (an index in `Database::files`), without
// their line ends, read again from the nearest block start before them.
bool file_lines(const Database& db, std::uint32_t file, std::uint32_t first, std::uint32_t last,
                std::vector<std::string>& lines, QueryError& error);

} // namespace spice::query::dspf
