// The DSPF files that a deck includes, each given to the definitions whose
// netlist it is (golden `dspf_included`; golden/NOTES.md, "DSPF"). A block
// belongs to the definition whose `.SUBCKT` line holds its first parasitic
// line; a block outside any `.SUBCKT` belongs to each definition (or the top
// level) that includes the file; a block with no parasitic line belongs to
// the file's first `.SUBCKT`, else to the top level.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "dspf/read.h"
#include "spice/netlist.h"
#include "text/interner.h"
#include "text/name_set.h"

namespace spice::dspf {

// A DSPF file that the deck includes, as read
struct IncludedFile {
    const SourceFile* file = nullptr; // of the deck
    // The parser read the file without its parasitic lines (IncludedReads):
    // `read.lines` gives the file line of each line it read.
    bool supplied = false;
    IncludedRead read;
    std::string error; // not empty: the file could not be read, and `read` is empty

    // The line of the file of a line of the parse
    std::uint32_t file_line(std::uint32_t line) const {
        return supplied ? read.lines.file_line(line) : line;
    }
};

// The blocks of one included file that belong to one definition
class IncludedDspf {
  public:
    IncludedDspf(const SubcktDef* def, const IncludedFile& file);

    const SubcktDef* def() const { return def_; } // null: the top level
    const IncludedFile& file() const { return *file_; }
    const std::string& path() const { return file_->read.source.path; }
    // `*|DIVIDER` and `*|DELIMITER`
    const Chars& chars() const { return file_->read.source.facts.chars; }

    // In file order
    std::size_t blocks() const { return blocks_.size(); }
    const IncludedBlock& block(std::size_t k) const { return file_->read.blocks[blocks_[k]]; }
    // The index of block `k` in the file
    std::uint32_t file_block(std::size_t k) const { return blocks_[k]; }
    // Whether the block `index` of the file is one of these
    bool holds_file_block(std::uint32_t index) const {
        return std::binary_search(blocks_.begin(), blocks_.end(), index);
    }
    // Of the parasitic lines of its blocks
    std::uint64_t resistors() const { return resistors_; }
    std::uint64_t capacitors() const { return capacitors_; }

    // Its nodes are those that its `*|P` and `*|I` records name, those that
    // lines outside the blocks name, and its own name; ground is a node of
    // ground's own block only. In any letter case. Each is a block index.
    bool block_named(std::string_view name, std::uint32_t& block) const;
    bool first_block_of(std::string_view node, std::uint32_t& block) const;
    // The blocks after the first that hold `node`, in file order
    std::vector<std::uint32_t> later_blocks_of(std::string_view node) const;
    // Of block `k`, as written, each once
    std::vector<std::string_view> nodes_of(std::size_t k) const;

    // The levels that the file flattens: `prefix` (lower case, ending with
    // the divider) starts a name of its parasitic lines.
    bool flattens(std::string_view prefix) const { return prefixes_.has(prefix); }

  private:
    friend std::vector<IncludedDspf> attach_included(const Netlist&,
                                                     const std::vector<IncludedFile>&);
    void add_block(std::uint32_t index);

    const SubcktDef* def_ = nullptr;
    const IncludedFile* file_ = nullptr;
    std::vector<std::uint32_t> blocks_;
    std::uint64_t resistors_ = 0;
    std::uint64_t capacitors_ = 0;
    NameSet prefixes_;
    Interner names_;                   // block names
    std::vector<std::uint32_t> named_; // by Sym of `names_`: the first block
    Interner nodes_;                   // ground as `0`
    std::vector<std::uint32_t> first_; // by Sym of `nodes_`: the first block
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> later_; // by Sym
};

// The included DSPFs of the first run: by file, in the order of `files`,
// then by definition, in the order of their first blocks. `files` must
// outlive the result.
std::vector<IncludedDspf> attach_included(const Netlist& netlist,
                                          const std::vector<IncludedFile>& files);

// A parasitic R or C line of a block, which the parser does not read
struct ParasiticLine {
    std::uint64_t at = 0;     // of its words in `ParasiticLines::text`
    std::uint32_t length = 0; // of its words there
    std::uint32_t line = 0;   // of the file
    std::uint32_t block = 0;  // in `IncludedRead::blocks`
    std::uint32_t column = 0; // of its name in its line
    RcLetter letter = RcLetter::R;
    Pin pin = Pin::Both; // which of its nodes are nodes of the block
};

// The parasitic lines of an included file, in file order. A block over the
// held size (`IncludedBlock::net.unchecked`) has none here.
struct ParasiticLines {
    std::vector<ParasiticLine> lines;
    // The name and the nodes of each line as its first line writes them, a
    // space between them (a word holds none)
    std::string text;
    // (hash of the element name in lower case, index in `lines`), sorted;
    // empty until `index_names`
    std::vector<std::pair<std::uint64_t, std::uint32_t>> by_name;

    // Its name and nodes (no `rest`)
    RcWords words(const ParasiticLine& line) const {
        std::string_view held = std::string_view(text).substr(line.at, line.length);
        RcWords read;
        const std::size_t name_end = held.find(' ');
        read.name = held.substr(0, name_end);
        held.remove_prefix(name_end + 1);
        const std::size_t node_end = held.find(' ');
        read.nodes[0] = held.substr(0, node_end);
        read.nodes[1] = held.substr(node_end + 1);
        return read;
    }
    // Fills `by_name`
    void index_names();
    // The first line of the blocks of `dspf` whose element is `name` (any
    // letter case), or null. After `index_names`.
    const ParasiticLine* named(std::string_view name, const IncludedDspf& dspf) const;
};

// Reads the file again; false when it is not the one that `file` read.
bool read_parasitics(const IncludedFile& file, ParasiticLines& lines, ReadError& error);

// The statement of `line` as the file writes it: its line and its `+` lines,
// with the comment lines between them. Reads its block again; false when the
// file is not the one that `file` read.
bool read_statement(const IncludedFile& file, const ParasiticLine& line, std::string& text,
                    ReadError& error);

} // namespace spice::dspf
