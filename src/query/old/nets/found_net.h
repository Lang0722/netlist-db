// A net of a definition, found by its name in a view, and what its pin list
// can miss. With an included DSPF, the logical view answers for the `*|NET`
// block of the node, the physical view for the nodes as written, with the
// pins of the parasitic lines read again from the file (dspf/reread.h).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/old/dspf/logical.h"
#include "query/old/dspf/reread.h"
#include "query/old/netkey.h"

namespace spice::query::old {

// Pins in line order: a slice of the definition's pin index, or an own list
// (the pins of more than one node)
class NetPins {
  public:
    NetPins() = default;
    explicit NetPins(View<NetPin> shared) : shared_(shared) {}
    explicit NetPins(std::vector<NetPin> own) : own_(std::move(own)) {}

    View<NetPin> view() const {
        return own_.empty() ? shared_ : View<NetPin>{own_.data(), own_.data() + own_.size()};
    }

  private:
    View<NetPin> shared_;
    std::vector<NetPin> own_;
};

// A net found in a definition
struct FoundNet {
    std::uint32_t asked_key = kNoKey; // before `.connect`
    dspf::LogicalNet net;             // in the logical view, the logical net
    NetPins pins;
    std::vector<dspf::ParasiticPin> parasitic; // physical view, in line order
    std::string spelled; // for a node that only parasitic lines name; else empty
    bool is_ground = false;
    bool is_global = false;
    bool is_port = false;
    bool only_parasitic = false; // only parasitic R and C touch it (logical view)
    std::vector<const ConnectedNet*> connected;

    // Pins (also parasitic only), a port, ground or global, a DSPF net, or
    // nodes that `.connect` joins
    bool is_a_net() const;
};

// `asked`: not empty, any letter case. False with the close names when
// there is no such net. With an included DSPF, the parasitic nodes and pins
// are read again from the file, and an error of that read is the error.
bool find_net(const Database& db, DefId def, std::string_view asked, NetView view,
              FoundNet& found, QueryError& error);

// In line order. `nodes`: keys before `.connect`; a joined node gives the
// pins of its joined net.
NetPins pins_on(const DefNets& nets, View<std::uint32_t> nodes);

NetPins logical_pins(const Database& db, const DefNets& nets, std::uint32_t key);

// Its DSPF block, ground as asked (`0` for a node joined to ground), the
// node that HSPICE keeps for a replaced node, else the deck's spelling.
std::string shown_name(const Database& db, const FoundNet& found, DefId def,
                       std::string_view asked);

// The elements among `pins` with no reader: their node lists are not trusted
std::vector<std::string> unparsed_on(const Database& db, DefId def, View<NetPin> pins);

// The element lines that a load error skipped: their pins are not known
View<SkippedLine> skipped_in(const Database& db, DefId def);

} // namespace spice::query::old
