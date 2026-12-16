// The first pass over a file (`read_facts`): the facts that every block
// is classified with (the names of its `*|NET` blocks, the ports of its
// first `.SUBCKT`, its header characters), and the detection of a DSPF
// (`is_dspf_file`).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/dspf/format/lines.h"
#include "query/dspf/format/syntax.h"
#include "query/flat_map.h"
#include "query/interner.h"

namespace spice::query::dspf {

// Names, in any letter case: a name is in the set or it is not.
class NameSet {
  public:
    void add(std::string_view name) { names_.intern(name); }
    bool has(std::string_view name) const {
        Sym found;
        return names_.find(name, found);
    }
    std::size_t size() const { return names_.size(); }
    // The name `index` (from 0, in the order they were added), in the
    // spelling it was added with
    std::string_view name(std::size_t index) const {
        return names_.name(Sym{static_cast<std::uint32_t>(index)});
    }

  private:
    Interner names_;
};

// What every block of a file is classified with: read by `read_facts`
// before the blocks.
struct FileFacts {
    // The last `*|DIVIDER` and `*|DELIMITER` of the file
    Chars chars;
    // The name of the first definition (`.SUBCKT` or `.MACRO`); empty
    // when the file has none
    std::string subckt;
    // The names of nets: the blocks, the ports of the first definition
    // (also on its `+` lines), ground
    NameSet nets;
};

// A set of the hashes of words, in any letter case. A hash can stand for
// two words, so a hit says that a word can be one of the set.
class Words {
  public:
    // Adds the words of `line` (split at white space, parentheses, `=`,
    // `,` and quotes).
    void add_line(std::string_view line);
    // Whether `word` can be one of the set
    bool may_hold(std::string_view word) const;

  private:
    FlatMap hashes_;
};

// What `read_facts` gives
struct Heads {
    FileFacts facts;
    // The name of each block, as written, in order
    std::vector<std::string> names;
    // The words of the lines outside the blocks (the devices of the
    // instance section, the `.` lines), when asked for: a node of a block
    // whose name is one of them can be a node of the netlist.
    Words words;
    DecodeNotes notes; // what the decoding found to report
};

// Whether the file `path` has a `*|DSPF` line in its first 50 lines (as
// the parser reads them). A file that cannot be read is no DSPF.
bool is_dspf_file(const std::string& path);

// Which words `read_facts` collects
enum class WantWords : std::uint8_t {
    Yes, // the words of the lines outside the blocks (`Heads::words`)
    No,
};

// Reads the facts of the file `path` into `heads`. False with the reason
// in `error` when the file cannot be read.
bool read_facts(const std::string& path, WantWords want, Heads& heads, std::string& error);

} // namespace spice::query::dspf
