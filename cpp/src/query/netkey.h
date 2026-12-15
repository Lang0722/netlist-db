// The key of a net: what makes two node names one net.
//
// A net of a definition has a key: the Sym of its name, or `kGroundKey`
// for every name of ground.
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
