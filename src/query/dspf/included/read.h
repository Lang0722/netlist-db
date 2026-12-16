// The read of an included DSPF: the text that the parser reads (the file
// without its parasitic lines, format/scanner.h), mapped to file lines, and
// what the load holds of each block. The first non-UTF-8 line and the first
// lone-CR line stay in the text, blank if left out, so the warnings name
// them.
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

struct IncludedBlock {
    DspfNet net;
    // Names that can be netlist nodes: its `*|P` and `*|I` names, and nodes
    // that a line outside the blocks also names
    std::vector<std::string> node_names;
    DefLine def = kNoDefLine; // of its first parasitic line, if any
};

// The R and C lines in the blocks of a file that are devices
struct Stray {
    std::size_t count = 0;
    std::uint32_t first_line = 0; // 0: none
};

struct IncludedRead {
    Source source;
    std::vector<IncludedBlock> blocks;
    Stray stray;
    // By definition: the name prefixes of its parasitic lines that end at
    // the divider (paths/flattened.h)
    std::unordered_map<DefLine, NameSet> prefixes;
    LineMap lines; // text line -> file line
};

// False when the file cannot be read to its end. `limit`: see `Scanner`.
bool read_included(const std::string& path, DecodedText& text, IncludedRead& read,
                   std::string& error, std::size_t limit = kBlockLimit);

} // namespace spice::query::dspf
