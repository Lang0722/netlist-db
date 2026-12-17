// The pins of a definition by net, built on the first query about one of its
// nets (most definitions are never asked about). Read through `DefNets::pins`.
#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "query/old/ids.h"
#include "query/old/rows.h"

namespace spice::query::old {

// model.h, which keeps the indexes, includes this file.
struct Database;
struct Def;
struct ConnectUnion;

struct NetPin {
    std::uint32_t elem = 0; // in `Def::elements`
    std::uint32_t pin = 0;  // the place among its nodes
};

// The pins of the first run of one definition by net key, in line order;
// nodes that `.connect` joins are under their joined net.
class NetIndex {
  public:
    NetIndex() = default;
    // `joins`: null when no `.connect` joins nodes
    NetIndex(const Database& db, const Def& def, const ConnectUnion* joins);

    View<NetPin> pins_of(std::uint32_t key) const;
    // The keys of the nets with pins, unordered
    std::vector<std::uint32_t> keys() const;

  private:
    // Each net has a slot. With at least one pin for every 4 names of the
    // deck, the slot is the key (ground after the last name): no map to
    // build or read. Else `slot_of_` numbers the nets of the definition.
    bool slot_is_key_ = false;
    std::unordered_map<std::uint32_t, std::uint32_t> slot_of_;
    std::vector<NetPin> pins_;          // slot after slot
    std::vector<std::uint32_t> starts_; // where each slot starts in `pins_`, then the pin count
};

} // namespace spice::query::old
