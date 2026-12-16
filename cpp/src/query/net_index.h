// The pins of a definition by net, for the queries about nets.
//
// The index of a definition is made on the first query about one of its
// nets (`Database::net_index`): most definitions of a deck are never
// asked about. The queries read it through `DefNets::pins` (netkey.h).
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

// One pin: the element (an index in `Def::elements`) and the place of
// the pin among its nodes
struct NetPin {
    std::uint32_t elem = 0;
    std::uint32_t pin = 0;
};

// The pins of the elements of the first run of one definition, by the
// key of their net (netkey.h). The pins of a net are in the order of the
// lines. The pins of the nodes that `.connect` joins are under the key of
// their joined net.
class NetIndex {
  public:
    NetIndex() = default;
    // The index of `def`, whose `.connect` statements join the nets of
    // `joins` (null: they join none)
    NetIndex(const Database& db, const Def& def, const ConnectUnion* joins);

    // The pins on the net with the key `key`
    View<NetPin> pins_of(std::uint32_t key) const;
    // The keys of the nets with pins, in no order
    std::vector<std::uint32_t> keys() const;

  private:
    template <class KeyOf>
    void fill_by_name(const Def& def, std::size_t names, KeyOf key_of);
    template <class KeyOf>
    void fill_by_net(const Def& def, KeyOf key_of);

    // The pins, net after net
    std::vector<NetPin> pins_;
    // Where the pins of each net are in `pins_`, kept in one of two ways.
    // A definition with many pins for the number of names of the deck
    // keeps the start of each net by the index of its name, with ground
    // after the last name and the number of pins at the end (4 bytes a
    // name). Another one keeps the range of each net by its key (one
    // entry a net), and `by_name_` is empty.
    std::vector<std::uint32_t> by_name_;
    std::unordered_map<std::uint32_t, Range32> by_net_;
};

} // namespace spice::query
