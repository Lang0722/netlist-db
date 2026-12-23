// Which R and C lines of one `*|NET` block are its parasitics: a union-find
// over the nodes of its resistors.
//
// A resistor is a parasitic when a chain of the resistors of the block
// joins it to a record name (the net, or the first name of a `*|P`, `*|I`
// or `*|S` record) and it touches no other net (the block names of the
// file, the ports of its first `.SUBCKT`, ground). A capacitor is one
// when one of its nodes is a node of the block, or its first node is
// `<net><delimiter>...`. The other R and C lines are devices.
#pragma once

#include <string_view>

#include "dspf/format/block.h"
#include "dspf/format/facts.h"

namespace spice::dspf {

// Sets the `pin` of each line of `block.rc`. `nets`: the other nets of the file.
void classify(BlockBuf& block, const NameSet& nets, std::string_view delimiter);

// For a block over the limit, with no connectivity check: a resistor that
// touches no other net, and every capacitor, are parasitics.
Pin unchecked_pin(RcLetter letter, const std::string_view nodes[2], std::string_view own,
                  const NameSet& nets);

} // namespace spice::dspf
