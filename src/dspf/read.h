// The read of an included DSPF: the text that the parser reads (the file
// without its parasitic lines, format/scanner.h), mapped to file lines, and
// what the load holds of each block. The first non-UTF-8 line and the first
// lone-CR line stay in the text, blank if left out, so the warnings name
// them.
#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "dspf/format/scanner.h"
#include "dspf/format/source.h"
#include "spice/parser.h"
#include "spice/text.h"
#include "text/line_map.h"
#include "text/name_set.h"

namespace spice::dspf {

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

// The prefixes of `name` that end at `divider`, also those without its first
// letter (the device-letter form: `mxb0/xi0/mn1` for the levels `xb0/xi0/`)
void add_prefixes(std::string_view name, std::string_view divider, NameSet& out);

// The included DSPF files, given to the parser without their parasitic lines
// (`ParseOptions::supply`). The parser asks from several threads at once.
class IncludedReads {
  public:
    // False for a file that is not a DSPF
    bool supply(const std::string& path, SuppliedText& supplied);
    // The files read, by path, in the order the parser asked for them
    std::vector<std::pair<std::string, IncludedRead>> take();

  private:
    std::mutex lock_;
    std::vector<std::pair<std::string, IncludedRead>> reads_;
};

} // namespace spice::dspf
