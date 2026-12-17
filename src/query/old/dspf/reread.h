// The lines of an included DSPF, read again from the file when a query
// needs them. Each read streams the blocks a block at a time, keeps only
// what it looks for, and reads every included DSPF of the definition in
// load order; the file must be the one that the load read.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/old/dspf/files.h"
#include "query/old/model.h"
#include "text/name_set.h"

namespace spice::query::old::dspf {

struct ParasiticPin {
    std::uint32_t line = 0; // of the file
    std::uint32_t pin = 0;  // from 0
    std::string element;    // as written
    ElemKind kind = ElemKind::Resistor;
    std::string node; // as written
};

// What the parasitic lines of a definition say of a node name
struct NodeFacts {
    bool has_block = false;
    std::uint32_t block = 0;        // the first that holds the node
    bool touched = false;           // a parasitic line has a pin on it
    std::string spelled;            // on the first line that names it; empty: none
    std::vector<std::string> close; // for a "not found" answer
};

struct NamedLine {
    const IncludedDspf* dspf = nullptr; // null when no line has the name
    std::uint32_t line = 0;             // of the file
    RcLetter letter = RcLetter::R;
    std::string statement; // the line with its `+` lines
    // With no such line, for a "not found" answer
    std::vector<std::string> close;
};

// Its records and the nodes its lines join to them, without ground unless
// it is ground's block. A block over the size the load holds is an error.
bool block_nodes(const IncludedDspf& dspf, std::uint32_t block, NameSet& nodes, QueryError& error);

// In line order, from every DSPF of the definition (a coupling capacitor of
// another block or file can be on the net). Every pin is kept, since a page
// merged with the device pins can start anywhere: at most two per line on
// the nodes, the net's own block bounded by `kBlockLimit`; about 100 bytes a
// pin, 40 MB for 200,000 parasitic lines.
bool parasitic_pins(const Database& db, DefId def, const NameSet& nodes,
                    std::vector<ParasiticPin>& pins, QueryError& error);

// `asked` in any letter case. The read stops once the block and a pin are
// found.
bool node_facts(const Database& db, DefId def, std::string_view asked, NodeFacts& facts,
                QueryError& error);

// The first line whose element is `name` (any letter case)
bool parasitic_named(const Database& db, DefId def, std::string_view name, NamedLine& found,
                     QueryError& error);

// Lines `first` to `last` (from 1, inclusive) of the file, without line
// ends, read from the nearest block start before them
bool file_lines(const Database& db, std::uint32_t file, std::uint32_t first, std::uint32_t last,
                std::vector<std::string>& lines, QueryError& error);

} // namespace spice::query::old::dspf
