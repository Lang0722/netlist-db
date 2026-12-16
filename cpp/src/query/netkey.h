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

} // namespace spice::query
