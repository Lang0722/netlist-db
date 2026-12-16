// The first pass over a file: the facts that every block is classified with
// (the `*|NET` names, the ports of the first `.SUBCKT`, the header
// characters), and the detection of a DSPF.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/dspf/format/lines.h"
#include "query/dspf/format/syntax.h"
#include "query/flat_map.h"
#include "query/name_set.h"

namespace spice::query::dspf {

struct FileFacts {
    Chars chars;        // the last `*|DIVIDER` and `*|DELIMITER`
    std::string subckt; // the first `.SUBCKT` or `.MACRO`; empty: none
    // The blocks, the ports of the first definition (also on its `+` lines),
    // ground
    NameSet nets;
};

// A set of the hashes of words, in any letter case. A hash can stand for
// two words, so a hit says that a word can be one of the set.
class Words {
  public:
    // Split at white space, parentheses, `=`, `,` and quotes
    void add_line(std::string_view line);
    bool may_hold(std::string_view word) const;

  private:
    FlatMap hashes_;
};

struct Heads {
    FileFacts facts;
    std::vector<std::string> names; // of the blocks, as written, in order
    // Of the lines outside the blocks, when asked for: a block node named
    // there can be a netlist node.
    Words words;
    DecodeNotes notes;
};

// A `*|DSPF` line in the first 50 lines (as the parser reads them). A file
// that cannot be read is no DSPF.
bool is_dspf_file(const std::string& path);

enum class WantWords : std::uint8_t { Yes, No };

bool read_facts(const std::string& path, WantWords want, Heads& heads, std::string& error);

} // namespace spice::query::dspf
