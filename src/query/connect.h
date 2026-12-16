// The nets that the `.connect` statements of a definition join: the key
// that each joined node takes and what each joined net holds, and what is
// wrong with the form of one statement.
//
// `.connect node1 node2` makes HSPICE evaluate the two nodes as one node.
// The statements of the first run are applied in the order of the deck.
// The rule of the name that a joined net keeps was measured (decks of
// `scripts/hspice_kit/connect`, `golden/NOTES.md`, "Nodes and nets"): the
// nodes that statements join make groups, and each group keeps the name
// of its oldest part.
//
// - Two nodes in no group make a new group, named `node1`
//   (`connect_basic`).
// - A node in no group joins the group of the other node, which keeps its
//   name, on either side of the statement: `.connect a b`, then `.connect
//   b c`, `.connect c b` or `.connect c a` give one net `a`
//   (`connect_chain`, `connect_second_kept`, `connect_first_replaced`),
//   and `.connect b c`, then `.connect a b`, one net `b`
//   (`connect_chain_rev`).
// - Two groups make one group named by the older one, whatever the order
//   of the names and the size of the groups (`connect2_two_groups`,
//   `connect2_groups_rev`, `connect2_group_sizes`).
//
// So a joined net keeps `node1` of its first statement. HSPICE writes
// each statement as "Node `node2` is replaced by node `node1`" all the
// same. A repeated statement, or one whose nodes are one net already
// (`.connect a a`, `.connect A a`: names are read in any letter case),
// changes nothing.
//
// Ground follows the same rule: `.connect 0 n` makes `n` ground
// (`connect_ground_first`), and so does `.connect b a` after `.connect 0
// a` (`connect3_ground_group_second`). But when ground is not the kept
// name of its net (`.connect n 0`, or `.connect a b` then `.connect 0
// a`), HSPICE replaces ground, finds no element on it, and rejects the
// deck (`connect_ground_second`, `connect3_ground_joins_group`). Such a
// statement is marked (`ConnectUnion::ground_lost`); the answers read the
// net as ground all the same.
//
// A net with a name of ground is ground. Else the kept name says what the
// net is, also in a subckt (measured): a `.global` name kept makes the
// net that `.global` net (`connect3_global_first`, and
// `connect2_two_globals_used` for two `.global` names), and a local name
// kept makes the net local, so a `.global` name that it replaces is that
// local net in this definition, and is not the `.global` net there
// (`connect2_global_used`, `connect3_global_joins_group`). The `.global`
// net of the other levels does not change.
//
// A statement that names a node that no element line and no port of its
// definition uses joins nothing: HSPICE ignores it with a warning,
// whichever side the name is on (`connect_unused_node`,
// `connect2_unused_first`; in a subckt, a `.global` name that no element
// of the subckt uses, `connect_global`, `connect_two_globals`). Another
// `.connect` line does not make a name used (`connect3_through_unused`),
// and an X line does (`connect3_used_by_x`).
//
// The statements of `.alter` blocks are not applied (answers describe the
// first run), nor those of an `.if` branch that HSPICE does not take
// (`connect_if_false`, `connect2_if_false_used`; see params/cond.h). A
// branch whose condition has no value here is applied, with a caveat.
//
// The load computes the outcome of each definition that has `.connect`
// statements, once (`Database::connect_unions`); a deck with none keeps
// nothing for them. The work is linear in the statements and in the pins
// of those definitions.
#pragma once

#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

#include "query/ids.h"

namespace spice::query {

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

// What the `.connect` statements of one definition do. What the readers
// rely on:
// - every value of `to` is a key of `nets`;
// - a key of `nets` is never a key of `to` (the key of a joined net is
//   its own key);
// - the key of a joined net is ground when it holds a name of ground,
//   else the key of the node that HSPICE keeps.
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

    // The key of the joined net of each joined node whose own key is not
    // the key of that net
    std::unordered_map<std::uint32_t, std::uint32_t> to;
    // The joined nets, by their key
    std::unordered_map<std::uint32_t, ConnectedNet> nets;
    std::vector<Unused> unused;
    std::vector<GroundLost> ground_lost;

    // Whether a statement of the first run joins two nodes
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

// The outcome of each definition of `db` that has `.connect` statements,
// by the index of the definition. A node is used when it is a port, a
// node of an element line of the first run (an X line too), or a node of
// a block of the included DSPF of the definition (whose parasitic lines
// HSPICE reads as element lines); ground is always used (HSPICE was not
// asked about a definition with no element on ground).
std::unordered_map<std::uint32_t, ConnectUnion> connect_unions(const Database& db);

// What the `.connect` statements of the definition `def` do, or null when
// it has none
const ConnectUnion* connect_outcome(const Database& db, DefId def);

// What is wrong with the form of a `.connect` statement. A statement with
// more than one of these has the first in this order: a statement that
// joins nothing joins no ports, and the rejection of two ports by HSPICE
// says more than the rule of the manual on names with a `.`.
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

} // namespace spice::query
