// Different nets in the order in which they came. Most lists are short, so they are searched; a
// long one, as of the followers of a clock, has a table.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "signal/flat.h"
#include "text/flat_map.h"

namespace spice::signal {

inline bool contains(const std::vector<Net>& nets, Net net) {
    return std::find(nets.begin(), nets.end(), net) != nets.end();
}

class NetList {
  public:
    // The place of `net` in the list, where it is added when it is new
    std::uint32_t add(Net net) {
        const auto place = static_cast<std::uint32_t>(nets_.size());
        if (place < kLong) {
            const auto known = std::find(nets_.begin(), nets_.end(), net);
            if (known != nets_.end()) return static_cast<std::uint32_t>(known - nets_.begin());
        } else {
            if (place == kLong) {
                for (std::uint32_t k = 0; k < kLong; ++k) places_.insert(nets_[k], k);
            }
            std::uint32_t known = 0;
            if (places_.find(net, known)) return known;
            places_.insert(net, place);
        }
        nets_.push_back(net);
        return place;
    }

    std::size_t size() const { return nets_.size(); }
    Net operator[](std::size_t k) const { return nets_[k]; }

  private:
    static constexpr std::uint32_t kLong = 16;

    std::vector<Net> nets_;
    FlatMap places_; // of a long list
};

} // namespace spice::signal
