// What simulations have left beside a netlist. A simulator calls its files as the one that it has
// simulated: `ldo.lis`, `ldo.tr0` and `ldo.mt0` for `ldo.sp`.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace spice::view {

// `ldo.tr0`, `ldo.tr1`, ...: the runs of one simulation (`.alter`, a sweep), by their numbers
struct ResultRuns {
    std::string from, to; // the names of the first and of the last one
    std::size_t count = 0;
    std::uint64_t size = 0; // in bytes, of the largest one
    // The netlist was changed after that
    bool is_old = false;
};

// The waveforms and measures in the folder of a netlist
struct ResultFiles {
    std::vector<ResultRuns> own;    // of this netlist, the newest first
    std::vector<ResultRuns> others; // of other ones there, without sizes and ages
    std::size_t more = 0;           // others that are not told
};
// `files`: all that the netlist `deck` is in
ResultFiles result_files(const std::string& deck, const std::vector<std::string>& files);

// The listings of this netlist beside it
std::vector<std::string> listings_of(const std::string& deck);

// Whether one of these files was changed after `result` was written
bool is_outdated(const std::string& result, const std::vector<std::string>& files);

} // namespace spice::view
