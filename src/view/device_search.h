// The devices in a level and in all below it that fit a filter (device_filter.h). A net in it is
// followed through the ports of all levels; where a condition is about the operating point, each
// instance is looked at, as each has its own.
#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "spice/count.h"
#include "view/navigator.h"

namespace spice::view {

// What tells the size of a device
enum Size : std::size_t { kWidth, kLength, kFingers, kFins, kValue, kTimes, kSizes };

// How many devices have the same model and size
struct SizeCount {
    std::string model; // or what it is, when its line names no model
    // NaN: it has none, or its text is no number: then it is in `texts`
    std::array<double, kSizes> numbers;
    std::array<std::string, kSizes> texts;
    std::size_t count = 0;
    Count copies = 0;
};

struct FoundDevices {
    // Of each cell below the level once, and in the circuit there
    std::size_t all = 0, fit = 0;
    Count all_copies = 0, fit_copies = 0;
    // `fit` counts those of each instance
    bool is_by_instance = false;
    // The nets that the filter names: those of the level, which were followed, by their full names;
    // and the names that the level does not have, which each cell was asked for
    std::vector<std::string> nets, names;
    std::vector<SizeCount> sizes;    // the most frequent ones first, a hundred at most
    std::size_t different_sizes = 0; // how many there are
    // Those that fit from the `first` one on, as Navigator::devices tells them: `{"cells":
    // [{"path", "cell", "copies", "devices"}, ...]}`
    std::string part;
    std::size_t shown = 0;
};

// False: `fault` says what cannot be understood, or that no device has such a value
bool search_devices(Navigator& in, std::string_view path, std::string_view filter,
                    std::size_t first, std::size_t most, FoundDevices& found, std::string& fault);

} // namespace spice::view
