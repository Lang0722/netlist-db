// A net of a definition, found by its name in a view, and what its pin
// list can miss.
//
// With an included DSPF, the nets of a definition are read through
// dspf/logical.h: the logical view answers for the logical net of the
// node (its `*|NET` block), the physical view for the nodes as written,
// with the pins of the parasitic lines, which are read again from the
// file (dspf/reread.h).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/dspf/logical.h"
#include "query/dspf/reread.h"
#include "query/netkey.h"

namespace spice::query {

// Pins in the order of the lines: a part of the pin index of a
// definition, or a list of their own (the pins of more than one node)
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
    std::uint32_t asked_key = kNoKey; // the key of the name asked, before `.connect`
    // The net of the answer: its key, its DSPF block and what `.connect`
    // joins to it. In the logical view, the logical net.
    dspf::LogicalNet net;
    NetPins pins;
    // The pins of parasitic lines (physical view), in the order of the
    // lines
    std::vector<dspf::ParasiticPin> parasitic;
    // The spelling of a node that only parasitic lines name; else empty
    std::string spelled;
    bool is_ground = false;
    bool is_global = false;
    bool is_port = false;
    // A node that only parasitic R and C touch (logical view)
    bool only_parasitic = false;
    // The nets that `.connect` statements join in it
    std::vector<const ConnectedNet*> connected;

    // Whether it names a net of the definition: a net with pins (also
    // only of parasitic lines), a port, a name that is one net at every
    // level, a DSPF net, or nodes that `.connect` joins
    bool is_a_net() const;
};

// Sets `found` to the net `asked` (not empty, any letter case) of `def`
// in `view`. False with the "not found" error and the close names when
// `def` has no such net. In a definition with an included DSPF, a name
// that the model does not have can be a node of its parasitic lines, and
// the physical view lists the parasitic pins: both read the file again,
// and an error of that read is the error.
bool find_net(const Database& db, DefId def, std::string_view asked, NetView view,
              FoundNet& found, QueryError& error);

// The pins on the nodes `nodes` (keys before `.connect`) of the
// definition of `nets`, in the order of the lines. A node that `.connect`
// joins gives the pins of its joined net.
NetPins pins_on(const DefNets& nets, View<std::uint32_t> nodes);

// The pins of the logical net of the node with the key `key`
NetPins logical_pins(const Database& db, const DefNets& nets, std::uint32_t key);

// The name in answers of the net `found`, asked as `asked`: its DSPF
// block, ground as asked (`0` for a node that `.connect` joins to
// ground), the node that HSPICE keeps for a node that `.connect`
// replaces, else the spelling of the deck.
std::string shown_name(const Database& db, const FoundNet& found, DefId def,
                       std::string_view asked);

// The names, as written, of the elements among `pins` of `def` whose type
// has no reader: their node lists are not trusted.
std::vector<std::string> unparsed_on(const Database& db, DefId def, View<NetPin> pins);

// The element lines of `def` that a load error skipped: their pins are
// not known.
View<SkippedLine> skipped_in(const Database& db, DefId def);

} // namespace spice::query
