#include "query/dspf/files.h"

#include <utility>

#include "query/netkey.h"

namespace spice::query::dspf {

DspfBlocks::DspfBlocks(std::string file_, std::shared_ptr<const Source> source_,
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

} // namespace spice::query::dspf
