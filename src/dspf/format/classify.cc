#include "dspf/format/classify.h"

#include <vector>

#include "text/chars.h"
#include "text/name_set.h"

namespace spice::dspf {

void classify(BlockBuf& block, const NameSet& nets, std::string_view delimiter) {
    const Sym own = block.own();
    std::vector<std::uint32_t> parent(block.nodes()); // by node
    for (std::size_t k = 0; k < parent.size(); ++k) parent[k] = static_cast<std::uint32_t>(k);
    // The set of a node, with path halving
    auto root = [&](Sym node) {
        std::uint32_t x = node.index;
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    };
    // a node is another net than the net of the block; by node, 0: not asked yet
    std::vector<std::uint8_t> other(parent.size(), 0);
    auto is_other = [&](Sym node) {
        std::uint8_t& known = other[node.index];
        if (known == 0) known = node != own && nets.has(block.node_name(node)) ? 1 : 2;
        return known == 1;
    };
    // the resistors that touch no other net join their nodes
    for (RcLine& line : block.rc) {
        if (line.letter != RcLetter::R || is_other(line.nodes[0]) || is_other(line.nodes[1])) {
            continue;
        }
        parent[root(line.nodes[0])] = root(line.nodes[1]);
        line.pin = Pin::Both; // when its set holds a record name: see below
    }
    std::vector<std::uint8_t> inside(parent.size(), 0); // by set: it holds a record name
    for (const NodeName& record : block.records) inside[root(record.node)] = 1;
    auto holds = [&](Sym node) { return inside[root(node)] != 0; };

    const std::string_view own_name = block.node_name(own);
    auto starts_with_own = [&](std::string_view name) {
        return name.size() > own_name.size() &&
               equals_ignore_case(name.substr(0, own_name.size()), own_name) &&
               starts_with(name.substr(own_name.size()), delimiter);
    };
    for (RcLine& line : block.rc) {
        if (line.letter == RcLetter::R) {
            if (!holds(line.nodes[0])) line.pin = Pin::None;
        } else if (holds(line.nodes[0]) || starts_with_own(block.node_name(line.nodes[0]))) {
            line.pin = Pin::First;
        } else if (holds(line.nodes[1])) {
            line.pin = Pin::Second;
        }
    }
}

Pin unchecked_pin(RcLetter letter, const std::string_view nodes[2], std::string_view own,
                  const NameSet& nets) {
    if (letter == RcLetter::C) return Pin::First;
    for (std::size_t k = 0; k < 2; ++k) {
        if (!equals_ignore_case(nodes[k], own) && nets.has(nodes[k])) return Pin::None;
    }
    return Pin::Both;
}

} // namespace spice::dspf
