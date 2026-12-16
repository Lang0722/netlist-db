#include "query/dspf/format/classify.h"

#include "text/chars.h"

namespace spice::query::dspf {

std::uint32_t BlockNodes::root(std::uint32_t x) {
    while (parent_[x] != x) {
        parent_[x] = parent_[parent_[x]];
        x = parent_[x];
    }
    return x;
}

void classify(const BlockBuf& block, const NameSet& nets, std::string_view delimiter,
              std::vector<Pin>& pins, BlockNodes& nodes) {
    const std::size_t count = block.nodes();
    const Sym own = block.own();
    nodes.parent_.resize(count);
    for (std::size_t k = 0; k < count; ++k) nodes.parent_[k] = static_cast<std::uint32_t>(k);
    nodes.other_.assign(count, 0);
    // a node is another net than the net of the block
    auto is_other = [&](Sym node) {
        std::uint8_t& known = nodes.other_[node.index];
        if (known == 0) known = node != own && nets.has(block.node_name(node)) ? 1 : 2;
        return known == 1;
    };
    // the resistors that touch no other net join their nodes
    pins.assign(block.rc.size(), Pin::None);
    for (std::size_t k = 0; k < block.rc.size(); ++k) {
        const RcLine& line = block.rc[k];
        if (line.letter != RcLetter::R || is_other(line.nodes[0]) || is_other(line.nodes[1])) {
            continue;
        }
        nodes.parent_[nodes.root(line.nodes[0].index)] = nodes.root(line.nodes[1].index);
        pins[k] = Pin::Both; // when its set holds a record name: see below
    }
    nodes.inside_.assign(count, 0);
    for (const NodeName& record : block.records) nodes.inside_[nodes.root(record.node.index)] = 1;

    const std::string_view own_name = block.node_name(own);
    auto starts_with_own = [&](std::string_view name) {
        return name.size() > own_name.size() &&
               equals_ignore_case(name.substr(0, own_name.size()), own_name) &&
               starts_with(name.substr(own_name.size()), delimiter);
    };
    for (std::size_t k = 0; k < block.rc.size(); ++k) {
        const RcLine& line = block.rc[k];
        if (line.letter == RcLetter::R) {
            if (pins[k] == Pin::Both && !nodes.holds(line.nodes[0])) pins[k] = Pin::None;
        } else if (nodes.holds(line.nodes[0]) || starts_with_own(block.node_name(line.nodes[0]))) {
            pins[k] = Pin::First;
        } else if (nodes.holds(line.nodes[1])) {
            pins[k] = Pin::Second;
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

} // namespace spice::query::dspf
