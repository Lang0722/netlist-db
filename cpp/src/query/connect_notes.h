// The sentences that answers write about `.connect`: how they cite its
// rule, and the caveats of an answer that depends on the statements of a
// definition. The rule itself is in connect.h; the diagnostics of the
// forms of a statement are written where they are found (the lowering,
// rejects.h). Each sentence names the deck that HSPICE ran for its rule.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "query/answers.h"
#include "query/model.h"

namespace spice::query {

// The rule of the kept node, as the caveats of the answers cite it
constexpr const char* kConnectRule =
    "HSPICE keeps the first node of the first `.connect` statement of the net, measured: decks "
    "of `scripts/hspice_kit/connect`";

// The most names or lines that one caveat lists
constexpr std::size_t kMaxListed = 20;

// The caveat of the pins `pins` of the element `e` whose nodes `.connect`
// joins to a node that HSPICE keeps (their `joined_net`); empty when
// there is none
std::string connect_pins_caveat(const Database& db, const Element& e,
                                const std::vector<PinNet>& pins);

// The caveat of the statements of the joined net `net` of `def` that are
// in a branch of an `.if` block whose condition has no value here
// (`Taken::Unknown`); empty when there is none
std::string connect_if_caveat(const Database& db, DefId def, const ConnectedNet& net);

} // namespace spice::query
