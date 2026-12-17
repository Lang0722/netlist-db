#include "query/old/dspf/files.h"

#include <utility>

#include "query/old/model.h"
#include "query/old/netkey.h"

namespace spice::query::old::dspf {

DspfBlocks::DspfBlocks(std::string file_, std::shared_ptr<const spice::dspf::Source> source_,
                       std::vector<DspfNet> nets_)
    : file(std::move(file_)), source(std::move(source_)), nets(std::move(nets_)) {
    for (std::size_t i = 0; i < nets.size(); ++i) {
        if (nets[i].key != kNoKey) by_name.insert(nets[i].key, static_cast<std::uint32_t>(i));
    }
}

RcCounts DspfBlocks::counts() const {
    RcCounts counts;
    for (const DspfNet& net : nets) {
        counts.resistors += net.r.count;
        counts.capacitors += net.c.count;
    }
    return counts;
}

IncludedDspf::IncludedDspf(DspfBlocks blocks_, DefId def_, std::uint32_t file_)
    : blocks(std::move(blocks_)), def(def_), file(file_) {
    for (std::size_t i = 0; i < blocks.nets.size(); ++i) {
        const auto block = static_cast<std::uint32_t>(i);
        for (const std::uint32_t node : blocks.nets[i].nodes) {
            if (!by_node.insert(node, block)) later_blocks[node].push_back(block);
        }
    }
}

const IncludedDspf* included_dspf(const Database& db, DefId def) {
    for (const IncludedDspf& dspf : db.included_dspf) {
        if (dspf.def == def) return &dspf;
    }
    return nullptr;
}

} // namespace spice::query::old::dspf
