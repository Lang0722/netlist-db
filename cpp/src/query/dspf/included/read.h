// The read of a DSPF that the deck includes (`read_included`; files.h):
// the text that the parser reads (the file without its parasitic lines,
// each line mapped to its line in the file; the rule is that of
// format/scanner.h), and what the load holds of each block. The first
// line with a byte that is not UTF-8 and the first line that a lone CR
// ends are in the text, blank when they are left out, so that the
// warnings name them.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "query/dspf/format/scanner.h"
#include "query/dspf/format/source.h"
#include "query/line_map.h"
#include "query/name_set.h"
#include "spice/text.h"

namespace spice::query::dspf {

// One block of an included DSPF
struct IncludedBlock {
    DspfNet net;
    // The names of its nodes that can be nodes of the netlist: its `*|P`
    // and `*|I` names, and the nodes that a line outside the blocks also
    // names. The load keeps those that the deck has.
    std::vector<std::string> node_names;
    // The definition that holds its first parasitic line; `kNoDefLine`
    // when it has none
    DefLine def = kNoDefLine;
};

// The R and C lines in the blocks of a file that are devices: how many,
// and the line of the first one (0: none)
struct Stray {
    std::size_t count = 0;
    std::uint32_t first_line = 0;
};

// What `read_included` holds of a file
struct IncludedRead {
    Source source;
    std::vector<IncludedBlock> blocks;
    Stray stray;
    // By definition: the prefixes of the names of its parasitic lines
    // that end at the divider (paths/flattened.h)
    std::unordered_map<DefLine, NameSet> prefixes;
    LineMap lines; // the line of the file of each line of the text
};

// Reads the DSPF at `path` for the parser: `text` is the text that it
// reads, and `read` what the load holds. False with the reason in `error`
// when the file cannot be read to its end. `limit`: see `Scanner`.
bool read_included(const std::string& path, DecodedText& text, IncludedRead& read,
                   std::string& error, std::size_t limit = kBlockLimit);

} // namespace spice::query::dspf
