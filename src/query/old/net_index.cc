// The pin index of a definition, by net.
#include "query/old/net_index.h"

#include "query/old/model.h"
#include "query/old/netkey.h"

namespace spice::query::old {

namespace {

using std::uint32_t;

// Of the first run
std::size_t pin_count(const Def& def) {
    std::size_t count = 0;
    for (const Element& e : def.elements) {
        if (e.alter == 0) count += e.pins.size();
    }
    return count;
}

} // namespace

NetIndex::NetIndex(const Database& db, const Def& def, const ConnectUnion* joins) {
    const GroundSyms ground(db);
    const std::size_t names = db.names.size();
    const std::size_t pins = pin_count(def);
    const bool slot_is_key = pins * 4 >= names;
    const uint32_t ground_slot = static_cast<uint32_t>(names);

    // A counting sort by slot, which keeps the line order of each net's pins.
    // `starts_[slot + 1]` counts the pins of the slot first.
    std::vector<uint32_t> slots; // of the pins, in line order
    slots.reserve(pins);
    starts_.assign(slot_is_key ? names + 2 : 1, 0);
    for (const Element& e : def.elements) {
        if (e.alter != 0) continue;
        for (Sym node : def.pins_of(e)) {
            uint32_t key = ground.key(node);
            if (joins != nullptr) key = joins->key(key);
            uint32_t slot = 0;
            if (slot_is_key) {
                slot = key == kGroundKey ? ground_slot : key;
            } else {
                const auto [found, is_new] =
                    slot_of_.try_emplace(key, static_cast<uint32_t>(slot_of_.size()));
                if (is_new) starts_.push_back(0);
                slot = found->second;
            }
            slots.push_back(slot);
            ++starts_[slot + 1];
        }
    }
    for (std::size_t s = 1; s < starts_.size(); ++s) starts_[s] += starts_[s - 1];
    std::vector<uint32_t> next(starts_.begin(), starts_.end() - 1);
    pins_.resize(pins);
    const uint32_t* slot_of_pin = slots.data();
    for (uint32_t i = 0; i < def.elements.size(); ++i) {
        const Element& e = def.elements[i];
        if (e.alter != 0) continue;
        for (uint32_t pin = 0; pin < e.pins.size(); ++pin) pins_[next[*slot_of_pin++]++] = {i, pin};
    }
    slot_is_key_ = slot_is_key;
}

View<NetPin> NetIndex::pins_of(uint32_t key) const {
    std::size_t slot = 0;
    if (slot_is_key_) {
        slot = key == kGroundKey ? starts_.size() - 2 : key;
        if (slot + 1 >= starts_.size()) return {};
    } else {
        const auto found = slot_of_.find(key);
        if (found == slot_of_.end()) return {};
        slot = found->second;
    }
    return {pins_.data() + starts_[slot], pins_.data() + starts_[slot + 1]};
}

std::vector<uint32_t> NetIndex::keys() const {
    std::vector<uint32_t> keys;
    if (!slot_is_key_) {
        for (const auto& [key, slot] : slot_of_) keys.push_back(key);
        return keys;
    }
    const std::size_t ground_slot = starts_.size() - 2;
    for (std::size_t s = 0; s + 1 < starts_.size(); ++s) {
        if (starts_[s] == starts_[s + 1]) continue;
        keys.push_back(s == ground_slot ? kGroundKey : static_cast<uint32_t>(s));
    }
    return keys;
}

} // namespace spice::query::old
