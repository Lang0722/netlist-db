// The caveats that answers write about `.connect`. Each sentence names the
// deck that HSPICE ran for its rule.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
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

// A net of a definition as `net_info` answers it, for its caveats
struct AskedNet {
    // Before `.connect`
    std::string_view asked;
    std::uint32_t asked_key = kNoKey;
    // Of the answer
    std::string_view shown;
    std::uint32_t key = kNoKey;
    // The answer is a DSPF net (a `*|NET` block names it)
    bool in_block = false;
    // The scope has a DSPF for this net: included in the definition, or a
    // `*|NET` block of a `.option sim_dspf` file
    bool dspf = false;
};

// The caveats of `asked` that come from its joined net `joined`. Those of
// `.alter` blocks are `connect_alter_caveats` (other_runs.h).
std::vector<std::string> connect_net_caveats(const Database& db, const DefNets& nets,
                                             const AskedNet& asked, const ConnectedNet& joined);

// The note of a trace that reaches the joined net `joined` of instance `path`
std::string connect_trace_note(const Database& db, const ConnectedNet& joined,
                               std::string_view name, std::string_view path);

// The caveat of the statements of `net` in an `.if` branch that is
// `Taken::Unknown`; empty when there is none
std::string connect_if_caveat(const Database& db, DefId def, const ConnectedNet& net);

} // namespace spice::query::old
