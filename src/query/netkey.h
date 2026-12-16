// The key of a net: the Sym index of its name, or `kGroundKey` for every name
// of ground; nodes that `.connect` joins share the key of the kept node.
// `DefNets` is the view of one definition's nets that the queries read.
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

constexpr std::uint32_t kNoKey = UINT32_MAX - 1;

constexpr std::string_view kGroundNames[] = {"0", "gnd", "gnd!", "ground"};

// In any letter case
bool is_ground_name(std::string_view name);

// The key of the net `name`, before `.connect`
std::uint32_t net_key(const Database& db, Sym name);

// `net_key` of a name as asked; kNoKey for a name the deck does not have
std::uint32_t asked_key(const Database& db, std::string_view name);

// Ground is not a `.global` name.
bool is_global_key(const Database& db, std::uint32_t key);

// `net_key` for loops over all the pins of a definition: compares the Syms of
// the ground names, so the loop reads no name text
class GroundSyms {
  public:
    explicit GroundSyms(const Database& db);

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

// The nets of one definition: ground for a name of ground, else the net that
// `.connect` joins the node to, else its own.
class DefNets {
  public:
    DefNets(const Database& db, DefId def);

    DefId def() const { return def_; }
    bool has_connect() const { return joins_ != nullptr; }
    std::uint32_t key(Sym node) const { return joined(net_key(db_, node)); }
    // From a node's own key
    std::uint32_t joined(std::uint32_t key) const { return joins_ ? joins_->key(key) : key; }
    // Null when no `.connect` joins its nodes
    const ConnectedNet* connected(std::uint32_t key) const;
    // `0` for ground, else the name of the node that HSPICE keeps
    std::string_view name(std::uint32_t key) const;
    // The spelling of `node` when `key` is its own, else `name(key)`
    std::string_view name_for(std::uint32_t key, Sym node) const;
    // The net `.connect` joins `node` to, when not its own; else empty
    std::string_view moved_to(Sym node) const;
    bool is_global(std::uint32_t key) const { return is_global_key(db_, key); }
    // The port places on the net, in order (a port joined by `.connect`
    // makes the joined net a port)
    std::vector<std::size_t> ports_on(std::uint32_t key) const;
    bool is_port(std::uint32_t key) const;
    // In line order; the first call builds the definition's pin index.
    View<NetPin> pins(std::uint32_t key) const { return index().pins_of(key); }
    // The keys of the nets with pins, unordered
    std::vector<std::uint32_t> keys() const { return index().keys(); }

  private:
    const NetIndex& index() const;

    const Database& db_;
    DefId def_;
    const ConnectUnion* joins_; // null when no statement of `def_` joins two nodes
};

} // namespace spice::query
