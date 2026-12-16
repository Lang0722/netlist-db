// A net of a definition, found by its name, and what its pin list can
// miss.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/netkey.h"

namespace spice::query {

// A net found in a definition
struct FoundNet {
    std::uint32_t asked_key = kNoKey; // the key of the name asked, before `.connect`
    std::uint32_t key = kNoKey;       // the key of the net
    View<NetPin> pins;                // in the order of the lines
    bool is_ground = false;
    bool is_global = false;
    bool is_port = false;
    // The net that `.connect` statements join in it; null when they join
    // none of its nodes
    const ConnectedNet* connected = nullptr;
};

// Sets `found` to the net `asked` (not empty, any letter case) of `def`:
// a net with pins, a port, a name that is one net at every level, or
// nodes that `.connect` joins. False when `def` has no such net.
bool find_net(const Database& db, DefId def, std::string_view asked, FoundNet& found);

// Sets `error` to the error of the net `asked`, which `def` does not
// have, with the close names of its nets and its ports. Returns false.
bool no_such_net(const Database& db, DefId def, std::string_view asked, QueryError& error);

// The name in answers of the net `found`, asked as `asked`: ground as
// asked (`0` for a node that `.connect` joins to ground), the node that
// HSPICE keeps for a node that `.connect` replaces, else the spelling of
// the deck.
std::string shown_name(const Database& db, const FoundNet& found, DefId def,
                       std::string_view asked);

// The names, as written, of the elements among `pins` of `def` whose type
// has no reader: their node lists are not trusted.
std::vector<std::string> unparsed_on(const Database& db, DefId def, View<NetPin> pins);

// The element lines of `def` that a load error skipped: their pins are
// not known.
View<SkippedLine> skipped_in(const Database& db, DefId def);

} // namespace spice::query
