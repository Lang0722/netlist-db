// The sentences that answers write about `.connect`: how they cite its
// rule, and the caveats of an answer that depends on the statements of a
// definition. The rule itself is in connect.h; the diagnostics of the
// forms of a statement are written where they are found (the lowering,
// rejects.h). Each sentence names the deck that HSPICE ran for its rule.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/model.h"
#include "query/netkey.h"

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

// A net of a definition as `net_info` answers it, for its caveats
struct AskedNet {
    // The name asked, and its key (before `.connect`)
    std::string_view asked;
    std::uint32_t asked_key = kNoKey;
    // The name and the key of the answer
    std::string_view shown;
    std::uint32_t key = kNoKey;
    // The answer is a DSPF net (its `*|NET` block names it)
    bool in_block = false;
    // The scope has a DSPF for this net: included in the definition, or a
    // `*|NET` block of a `.option sim_dspf` file
    bool dspf = false;
};

// The caveats of the net `asked` of the definition of `nets` that come
// from the net `joined` that `.connect` statements join in it: the node
// that HSPICE keeps, the nodes, what makes the net ground or a `.global`
// net, and the statements in `.if` branches. Those of `.alter` blocks are
// in other_runs.h (`connect_alter_caveats`).
std::vector<std::string> connect_net_caveats(const Database& db, const DefNets& nets,
                                             const AskedNet& asked, const ConnectedNet& joined);

// The note of a trace that reaches the joined net `joined` (named `name`)
// of the instance `path`: the trace goes on from all its nodes.
std::string connect_trace_note(const Database& db, const ConnectedNet& joined,
                               std::string_view name, std::string_view path);

// The caveat of the statements of the joined net `net` of `def` that are
// in a branch of an `.if` block whose condition has no value here
// (`Taken::Unknown`); empty when there is none
std::string connect_if_caveat(const Database& db, DefId def, const ConnectedNet& net);

} // namespace spice::query
