// A map from a 64-bit key to a 32-bit value, kept in two flat arrays.
//
// The searches of the hierarchy look up millions of small keys (a pair of
// ids: `pair_key`). A node for each entry, as `std::unordered_map` keeps
// them, costs an allocation for each and a cache miss for each lookup;
// here an entry is 12 bytes of two arrays, with no allocation of its own.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace spice::query {

// Two ids as one key of a map
inline std::uint64_t pair_key(std::uint32_t a, std::uint32_t b) {
    return (static_cast<std::uint64_t>(a) << 32) | b;
}

// The keys are any numbers but UINT64_MAX, which marks an empty slot (as
// a pair of ids: "no id" twice).
class FlatMap {
  public:
    // Sets `value` to the value of `key`. False when the map has no such
    // key.
    bool find(std::uint64_t key, std::uint32_t& value) const {
        if (keys_.empty()) return false;
        for (std::size_t at = slot_of(key);; at = (at + 1) & (keys_.size() - 1)) {
            if (keys_[at] == kEmpty) return false;
            if (keys_[at] == key) {
                value = values_[at];
                return true;
            }
        }
    }

    // Adds `key` with `value`. False, and nothing changes, when the map
    // has the key.
    bool insert(std::uint64_t key, std::uint32_t value) {
        if (4 * (size_ + 1) > 3 * keys_.size()) grow();
        std::size_t at = slot_of(key);
        while (keys_[at] != kEmpty) {
            if (keys_[at] == key) return false;
            at = (at + 1) & (keys_.size() - 1);
        }
        keys_[at] = key;
        values_[at] = value;
        ++size_;
        return true;
    }

    std::size_t size() const { return size_; }

  private:
    static constexpr std::uint64_t kEmpty = UINT64_MAX;

    // The slot where the search of `key` starts: the key is looked for
    // from there on, slot by slot. The multiplication mixes every bit of
    // the key into the high bits, which choose the slot.
    std::size_t slot_of(std::uint64_t key) const {
        return static_cast<std::size_t>((key * 0x9e3779b97f4a7c15ULL) >> 32) & (keys_.size() - 1);
    }

    // Doubles the table: its size is a power of 2, and at most 3 of 4
    // slots are used.
    void grow() {
        const std::size_t size = keys_.empty() ? 16 : 2 * keys_.size();
        std::vector<std::uint64_t> keys(size, kEmpty);
        std::vector<std::uint32_t> values(size);
        keys.swap(keys_);
        values.swap(values_);
        size_ = 0;
        for (std::size_t at = 0; at < keys.size(); ++at) {
            if (keys[at] != kEmpty) insert(keys[at], values[at]);
        }
    }

    std::vector<std::uint64_t> keys_;
    std::vector<std::uint32_t> values_;
    std::size_t size_ = 0;
};

} // namespace spice::query
