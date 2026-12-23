// A table from the names of a list to their places in it, for the names of nodes and elements
// (`same_name`). It holds no name, but 12 bytes for each: the list has them. So each function
// takes `name_of`, which gives the name at a place.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "text/chars.h"

namespace spice {

class NameTable {
  public:
    static constexpr std::uint32_t kNone = 0xFFFFFFFFu;

    NameTable() = default; // not made: it has no look-up
    // The names at the places before `count`. Of a name given twice the first place counts.
    template <class NameOf>
    NameTable(std::size_t count, NameOf name_of) : slots_(count + count / 2 + 1) {
        for (std::uint32_t place = 0; place < count; ++place) {
            const std::string_view name = name_of(place);
            longest_ = std::max(longest_, name.size());
            const std::uint64_t hash = name_hash(name);
            Slot& slot = slots_[slot_of(name, hash, name_of)];
            if (slot.place == kNone) slot = Slot{short_hash(hash), place};
        }
    }

    bool is_made() const { return !slots_.empty(); }

    // The place of `name`, or kNone
    template <class NameOf>
    std::uint32_t find(std::string_view name, NameOf name_of) const {
        return slots_[slot_of(name, name_hash(name), name_of)].place;
    }

    // Calls `f(place, after)` for each name that `path` starts with, up to a `.` or to its end, the
    // shortest name first: a name can hold a `.`. `after` is the place in the path after that `.`
    template <class NameOf, class F>
    void for_each_start(std::string_view path, NameOf name_of, F f) const {
        std::uint64_t hash = kNameHashStart;
        std::size_t hashed = 0; // of the path
        std::size_t length = 0; // of the name, without its escapes
        for (std::size_t k = 0; k <= path.size() && length <= longest_; ++k, ++length) {
            const std::size_t end = k;
            if (k < path.size() && is_escape(path, k)) ++k;
            if (k < path.size() && path[k] != '.') continue;
            hash = name_hash(path.substr(hashed, end - hashed), hash);
            hashed = end;
            const Slot& slot = slots_[slot_of(path.substr(0, end), hash, name_of)];
            if (slot.place != kNone) f(slot.place, k + 1);
        }
    }

  private:
    struct Slot {
        std::uint32_t hash = 0;
        std::uint32_t place = kNone;
    };

    // (the last bytes of a name reach few bits of its `name_hash`)
    static std::uint32_t short_hash(std::uint64_t hash) {
        return static_cast<std::uint32_t>(hash * 0x9E3779B97F4A7C15 >> 32);
    }

    // The slot of `name`, or the empty one where it goes: open addressing with a linear probe
    template <class NameOf>
    std::size_t slot_of(std::string_view name, std::uint64_t hash, NameOf name_of) const {
        const std::uint32_t wanted = short_hash(hash);
        std::size_t k = static_cast<std::size_t>(std::uint64_t{wanted} * slots_.size() >> 32);
        while (slots_[k].place != kNone &&
               !(slots_[k].hash == wanted && same_name(name_of(slots_[k].place), name))) {
            k = k + 1 < slots_.size() ? k + 1 : 0;
        }
        return k;
    }

    std::vector<Slot> slots_; // two of three are used
    std::size_t longest_ = 0; // the length of the longest name
};

// The names of the lines of `list`, for a NameTable
template <class T>
auto line_names(const std::vector<T>& list) {
    return [&list](std::size_t place) { return list[place].name(); };
}

} // namespace spice
