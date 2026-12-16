// Which R and C lines of one `*|NET` block are its parasitics: a
// union-find over the nodes of the resistors of the block, for one block
// at a time.
//
// A resistor is a parasitic when a chain of the resistors of the block
// joins it to a record name (the net, or the first name of a `*|P`, `*|I`
// or `*|S` record) and it touches no other net (the block names of the
// file, the ports of its first `.SUBCKT`, ground). A capacitor is one
// when one of its nodes is a node of the block, or its first node is
// `<net><delimiter>...`. The other R and C lines are devices.
#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "query/dspf/format/block.h"
#include "query/dspf/format/facts.h"

namespace spice::query::dspf {

// The nodes of one block after `classify`: the record names, and the
// nodes that the resistors of the block join to them.
class BlockNodes {
  public:
    // Whether the node `node` of the block is in a set that holds a
    // record name
    bool holds(Sym node) { return inside_[root(node.index)] != 0; }

  private:
    friend void classify(const BlockBuf&, const NameSet&, std::string_view, std::vector<Pin>&,
                         BlockNodes&);

    // The root of the set of `x` (with path halving)
    std::uint32_t root(std::uint32_t x);

    std::vector<std::uint32_t> parent_; // by node
    std::vector<std::uint8_t> inside_;  // by set: it holds a record name
    // By node: it is another net (1), or not (2); 0: not asked yet
    std::vector<std::uint8_t> other_;
};

// Picks the parasitics among the R and C lines of `block` (see above;
// `nets`: the other nets of the file, `delimiter`: its `*|DELIMITER`).
// The pin of each line goes to `pins`, by `block.rc`, and the nodes of
// the block to `nodes`.
void classify(const BlockBuf& block, const NameSet& nets, std::string_view delimiter,
              std::vector<Pin>& pins, BlockNodes& nodes);

// The pin of an R or C line (`letter`, with the nodes `nodes`) of a block
// of the net `own` that is not held (over the limit), with no
// connectivity check: a resistor that touches no other net, and every
// capacitor, are parasitics.
Pin unchecked_pin(RcLetter letter, const std::string_view nodes[2], std::string_view own,
                  const NameSet& nets);

} // namespace spice::query::dspf
