// The key of a net: what makes two node names one net, and the nets of a
// definition as the answers read them.
//
// A net of a definition has a key: the Sym of its name, or `kGroundKey`
// for every name of ground. In a definition with `.connect` statements,
// the nodes that they join are one net, with the key of the node that
// HSPICE keeps (connect.h). `DefNets` gives the view of one definition
// that the queries ask: the key of a node, whether a net is a port or a
// `.global` net, the name of a net and its pins.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "query/model.h"

namespace spice::query {

// The key of ground; the other keys are the indexes of Syms.
constexpr std::uint32_t kGroundKey = UINT32_MAX;

// A key that no net has
constexpr std::uint32_t kNoKey = UINT32_MAX - 1;

// The names of ground
constexpr std::string_view kGroundNames[] = {"0", "gnd", "gnd!", "ground"};

// Whether `name` is a name of ground (`0`, `gnd`, `gnd!`, `ground`), in
// any letter case.
bool is_ground_name(std::string_view name);

// The key of the net `name`, before `.connect`
std::uint32_t net_key(const Database& db, Sym name);

// The key of a net name as asked (any letter case), before `.connect`:
// kNoKey for a name that the deck does not have
std::uint32_t asked_key(const Database& db, std::string_view name);

// Whether the net with the key `key` has a `.global` name (ground is not
// one)
bool is_global_key(const Database& db, std::uint32_t key);

// `net_key` for the loops over all the pins of a definition: the names of
// ground that the deck has, as Syms, so that a loop reads no name
class GroundSyms {
  public:
    explicit GroundSyms(const Database& db);

    // `net_key` of `node`
    std::uint32_t key(Sym node) const {
        for (std::size_t k = 0; k < count_; ++k) {
            if (syms_[k] == node) return kGroundKey;
        }
        return node.index;
    }

  private:
    std::array<Sym, 4> syms_;
    std::size_t count_ = 0;
};

// The nets of one definition, as every query reads them: the net of a
// node is ground for a name of ground, else the net that `.connect` joins
// it to (connect.h), else its own.
class DefNets {
  public:
    DefNets(const Database& db, DefId def);

    DefId def() const { return def_; }
    // Whether the `.connect` statements of the definition join two nodes
    bool has_connect() const { return joins_ != nullptr; }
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
    // The name of the net with the key `key` that the node `node` is on:
    // the spelling of the node when the key is its own, else `name(key)`
    std::string_view name_for(std::uint32_t key, Sym node) const;
    // The name of the net that `.connect` joins the node `node` to, when
    // that is not the node's own net; else empty
    std::string_view moved_to(Sym node) const;
    // Whether the net with the key `key` is a `.global` net
    bool is_global(std::uint32_t key) const { return is_global_key(db_, key); }
    // The places of the ports of the definition on the net with the key
    // `key`, in order. A port that `.connect` joins to a node makes the
    // net of both a port.
    std::vector<std::size_t> ports_on(std::uint32_t key) const;
    // Whether the net with the key `key` is a port of the definition
    bool is_port(std::uint32_t key) const;
    // The pins on the net with the key `key`, in the order of the lines.
    // The first call makes the pin index of the definition (net_index.h).
    View<NetPin> pins(std::uint32_t key) const { return index().pins_of(key); }
    // The keys of the nets with pins, in no order
    std::vector<std::uint32_t> keys() const { return index().keys(); }

  private:
    const NetIndex& index() const;

    const Database& db_;
    DefId def_;
    const ConnectUnion* joins_; // null when no statement of `def_` joins two nodes
};

} // namespace spice::query
