// The nets that the `.connect` statements of a definition join, and what is
// wrong with the form of one statement.
// Rules measured on HSPICE: golden/NOTES.md, "Nodes and nets"; choices: "`.connect`".
//
// The statements of the first run are applied in deck order; each joined net
// keeps the name of its oldest group, so `node1` of its first statement.
// Statements of `.alter` blocks and of untaken `.if` branches are not applied.
// Computed once per definition at load (`Database::connect_unions`), linear in
// the statements and in the pins of those definitions.
#pragma once

#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

#include "query/old/ids.h"

namespace spice::query::old {

// model.h, which keeps the outcomes, includes this file.
struct Database;
struct Def;
struct ConnectDef;

// One net that `.connect` statements join
struct ConnectedNet {
    // The names of its nodes, each once (by key), in the order of the
    // statements (`node1` before `node2`)
    std::vector<Sym> nodes;
    // The statements that name its nodes: indexes in `Def::connects`, in
    // the order of the deck
    std::vector<std::uint32_t> statements;
    // It holds ground and keeps another name: HSPICE rejects the deck
    // (the answers read it as ground).
    bool ground_lost = false;
};

// What the `.connect` statements of one definition do. Invariants:
// - every value of `to` is a key of `nets`, and no key of `nets` is a key of `to`;
// - the key of a joined net is ground when it holds a name of ground, else
//   the key of the node that HSPICE keeps.
struct ConnectUnion {
    // A statement of the first run that names a node that the definition
    // does not use: HSPICE ignores it.
    struct Unused {
        std::uint32_t statement; // an index in `Def::connects`
        Sym node;                // the first such node
    };
    // A statement that makes ground part of a net that keeps another
    // name: HSPICE rejects the deck.
    struct GroundLost {
        std::uint32_t statement; // an index in `Def::connects`
        std::uint32_t kept;      // the key of that name
    };

    // Joined node key -> key of its net, for the nodes whose key differs
    std::unordered_map<std::uint32_t, std::uint32_t> to;
    std::unordered_map<std::uint32_t, ConnectedNet> nets;
    std::vector<Unused> unused;
    std::vector<GroundLost> ground_lost;

    bool joins() const { return !nets.empty(); }
    // The key of the joined net of a node with the key `key` (`key` itself
    // when no statement joins it to another node)
    std::uint32_t key(std::uint32_t key) const;
    // The joined net with the key `key`, or null when no statement joins
    // its nodes
    const ConnectedNet* net(std::uint32_t key) const;
};

// Whether the statement `connect` is in no `.if` branch, or in one that
// HSPICE takes or whose condition has no value here
bool maybe_taken(const Database& db, const ConnectDef& connect);

// The outcome of the `.connect` statements of `def`, where `used(key)`
// says whether the definition uses the node with that key
ConnectUnion join_connects(const Database& db, const Def& def,
                           const std::function<bool(std::uint32_t)>& used);

// The outcome of each definition of `db` that has `.connect` statements, by
// definition index. A node is used when it is a port, a node of an element
// line of the first run (X lines too) or of a block of the definition's
// included DSPF; ground is always used.
std::unordered_map<std::uint32_t, ConnectUnion> connect_unions(const Database& db);

// What the `.connect` statements of the definition `def` do, or null when
// it has none
const ConnectUnion* connect_outcome(const Database& db, DefId def);

// What is wrong with the form of a `.connect` statement. A statement with
// several problems gets the first in this order.
enum class ConnectProblem {
    None,
    SameNode,     // two names that are one node: nothing to join
    TwoPorts,     // two ports of the definition: HSPICE rejects the deck
    Hierarchical, // a name with a `.`: a node of another level, which the manual forbids
};

// The problem of the statement `connect` of the definition `def`. For
// Hierarchical, `node` is the first name with a `.`.
ConnectProblem connect_problem(const Database& db, DefId def, const ConnectDef& connect,
                               Sym& node);

} // namespace spice::query::old
