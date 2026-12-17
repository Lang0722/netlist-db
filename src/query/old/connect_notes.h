// The caveats that answers write about `.connect`. Each sentence names the
// deck that HSPICE ran for its rule.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "query/answers.h"
#include "query/old/model.h"
#include "query/old/netkey.h"

namespace spice::query::old {

constexpr const char* kConnectRule =
    "HSPICE keeps the first node of the first `.connect` statement of the net, measured: decks "
    "of `scripts/hspice_kit/connect`";

// The most names or lines that one caveat lists
constexpr std::size_t kMaxListed = 20;

// The caveat of the pins of `e` that have a `joined_net`; empty when none has
std::string connect_pins_caveat(const Database& db, const Element& e,
                                const std::vector<PinNet>& pins);

// The caveat of the statements of `net` in an `.if` branch that is
// `Taken::Unknown`; empty when there is none
std::string connect_if_caveat(const Database& db, DefId def, const ConnectedNet& net);

} // namespace spice::query::old
