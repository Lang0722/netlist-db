// The key of a net: what makes two node names one net, and the nets of a
// definition as the answers read them.
//
// A net of a definition has a key: the Sym of its name, or `kGroundKey`
// for every name of ground. In a definition with `.connect` statements,
// the nodes that they join are one net, with the key of the node that
// HSPICE keeps (connect.h). `DefNets` gives the view of one definition
// that the queries ask.
#pragma once

#include <cstdint>
#include <string_view>

#include "query/model.h"

namespace spice::query {

// The key of ground; the other keys are the indexes of Syms.
constexpr std::uint32_t kGroundKey = UINT32_MAX;

// Whether `name` is a name of ground (`0`, `gnd`, `gnd!`, `ground`), in
// any letter case.
bool is_ground_name(std::string_view name);

// The key of the net `name`, before `.connect`
std::uint32_t net_key(const Database& db, Sym name);

// The nets of one definition, as every query reads them: the net of a
// node is ground for a name of ground, else the net that `.connect` joins
// it to (connect.h), else its own.
class DefNets {
  public:
    DefNets(const Database& db, DefId def);

    DefId def() const { return def_; }
    // The key of the net of the node `node`
    std::uint32_t key(Sym node) const { return joined(net_key(db_, node)); }
    // The key of the net of a node whose own key is `key`
    std::uint32_t joined(std::uint32_t key) const { return joins_ ? joins_->key(key) : key; }
    // The net with the key `key`, when `.connect` statements join its
    // nodes; else null
    const ConnectedNet* connected(std::uint32_t key) const;
    // The name in answers of the net with the key `key`: `0` for ground,
    // else the name of the node that HSPICE keeps
    std::string_view name(std::uint32_t key) const;
    // The name of the net that `.connect` joins the node `node` to, when
    // that is not the node's own net; else empty
    std::string_view moved_to(Sym node) const;

  private:
    const Database& db_;
    DefId def_;
    const ConnectUnion* joins_; // null when no statement of `def_` joins two nodes
};

} // namespace spice::query
