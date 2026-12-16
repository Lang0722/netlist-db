// The pin index of a definition, by net.
#include "query/net_index.h"

#include "query/model.h"
#include "query/netkey.h"

namespace spice::query {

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
    const std::size_t names = db.names.size();
    pins_.resize(pin_count(def));
    const bool by_name = pins_.size() * 4 >= names;
    const GroundSyms ground(db);
    // Two instantiations, so a definition with no `.connect` pays nothing
    // per pin for it
    if (joins == nullptr) {
        auto key_of = [&](Sym node) { return ground.key(node); };
        by_name ? fill_by_name(def, names, key_of) : fill_by_net(def, key_of);
    } else {
        auto key_of = [&](Sym node) { return joins->key(ground.key(node)); };
        by_name ? fill_by_name(def, names, key_of) : fill_by_net(def, key_of);
    }
}

// A counting sort by name slot. `by_name_[s]` is where the next pin of slot
// `s - 1` goes: after the last pass, where slot `s` starts.
template <class KeyOf>
void NetIndex::fill_by_name(const Def& def, std::size_t names, KeyOf key_of) {
    auto slot_of = [&](Sym node) {
        const uint32_t key = key_of(node);
        return key == kGroundKey ? names : key;
    };
    by_name_.assign(names + 3, 0);
    for (const Element& e : def.elements) {
        if (e.alter != 0) continue;
        for (Sym node : def.pins_of(e)) ++by_name_[slot_of(node) + 2];
    }
    for (std::size_t s = 1; s < by_name_.size(); ++s) by_name_[s] += by_name_[s - 1];
    for (uint32_t i = 0; i < def.elements.size(); ++i) {
        const Element& e = def.elements[i];
        if (e.alter != 0) continue;
        uint32_t pin = 0;
        for (Sym node : def.pins_of(e)) pins_[by_name_[slot_of(node) + 1]++] = {i, pin++};
    }
    by_name_.pop_back();
}

// A counting sort by net: the end of a range is where its next pin goes.
template <class KeyOf>
void NetIndex::fill_by_net(const Def& def, KeyOf key_of) {
    for (const Element& e : def.elements) {
        if (e.alter != 0) continue;
        for (Sym node : def.pins_of(e)) ++by_net_[key_of(node)].end;
    }
    uint32_t at = 0;
    for (auto& [key, range] : by_net_) {
        const uint32_t count = range.end;
        range = {at, at};
        at += count;
    }
    for (uint32_t i = 0; i < def.elements.size(); ++i) {
        const Element& e = def.elements[i];
        if (e.alter != 0) continue;
        uint32_t pin = 0;
        for (Sym node : def.pins_of(e)) {
            Range32& range = by_net_.find(key_of(node))->second;
            pins_[range.end++] = {i, pin++};
        }
    }
}

View<NetPin> NetIndex::pins_of(uint32_t key) const {
    const NetPin* pins = pins_.data();
    if (by_name_.empty()) {
        const auto range = by_net_.find(key);
        if (range == by_net_.end()) return {};
        return {pins + range->second.start, pins + range->second.end};
    }
    // Ground is after the last name, then the pin count.
    const std::size_t slot = key == kGroundKey ? by_name_.size() - 2 : key;
    if (slot + 1 >= by_name_.size()) return {};
    return {pins + by_name_[slot], pins + by_name_[slot + 1]};
}

std::vector<uint32_t> NetIndex::keys() const {
    std::vector<uint32_t> keys;
    if (by_name_.empty()) {
        for (const auto& [key, range] : by_net_) keys.push_back(key);
        return keys;
    }
    const std::size_t ground = by_name_.size() - 2;
    for (std::size_t s = 0; s + 1 < by_name_.size(); ++s) {
        if (by_name_[s] == by_name_[s + 1]) continue;
        keys.push_back(s == ground ? kGroundKey : static_cast<uint32_t>(s));
    }
    return keys;
}

} // namespace spice::query
