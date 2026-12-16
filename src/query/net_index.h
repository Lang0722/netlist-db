// The pins of a definition by net, built on the first query about one of its
// nets (most definitions are never asked about). Read through `DefNets::pins`.
#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "query/ids.h"
#include "query/rows.h"

namespace spice::query {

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
    template <class KeyOf>
    void fill_by_name(const Def& def, std::size_t names, KeyOf key_of);
    template <class KeyOf>
    void fill_by_net(const Def& def, KeyOf key_of);

    std::vector<NetPin> pins_; // net after net
    // Where each net's pins are in `pins_`, one of two ways. With many pins for
    // the deck's names: `by_name_[name index]` is the start, with ground after
    // the last name and the pin count at the end. Else `by_net_` holds a range
    // per net and `by_name_` is empty.
    std::vector<std::uint32_t> by_name_;
    std::unordered_map<std::uint32_t, Range32> by_net_;
};

} // namespace spice::query
