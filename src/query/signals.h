// What the questions about signals share: the circuit as a signal sees it (src/signal), with the
// nets of the DSPF files that the deck includes, the net that a name names there, and the names
// that the answers show. Made at the first of these questions and kept (Session::with_signals).
// What is asked of a net, and not of a signal, has nets of its own: Session::with_nets.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "elab/circuit_names.h"
#include "query/answers.h"
#include "query/net_names.h"
#include "query/session.h"
#include "signal/blocks.h"
#include "signal/drivers.h"
#include "signal/port_roles.h"

namespace spice::query {

class Signals {
  public:
    // The session must outlive this. (Not inside Session::with_readers: this is.) `has_meters`: a
    // source of 0 V is a wire, and not a device between two nets.
    explicit Signals(const Session& session, bool has_meters = true);

    const Session& session() const { return session_; }
    const Circuit& circuit() const { return session_.circuit(); }
    const signal::CellTables& tables() const { return blocks_.tables(); }
    signal::Blocks& blocks() { return blocks_; }
    signal::PortRoles& port_roles() { return port_roles_; }
    CircuitNames& names() { return names_; }

    const NetNames& net_names() const { return net_names_; }

    // A name of the netlist as the answers show it: in lower case, or as it is written
    // (LoadOptions::as_written)
    std::string shown(std::string_view name) const;
    // Of a line of a cell, by its number (CellPins), as it is shown
    std::string line_name(CellId id, std::uint32_t line) const;
    // `mosfet`, `resistor`, ...: of an X line that is one device, that of the device
    std::string kind_of(CellId id, std::uint32_t line) const;
    // The subckt of an X line, the model of another one without the number of a bin; empty for none
    std::string model_of(CellId id, std::uint32_t line) const;
    // A pin is a number as in signal::PinAt: `a` of an instance, `g` of a transistor.
    std::string pin_name(CellId id, std::uint32_t line, std::uint32_t pin) const;

    // What an answer about signals takes for granted: names that tell what a device is, resistors
    // that are wires, the first run
    const std::vector<std::string>& caveats() const { return caveats_; }

  private:
    void find_caveats();
    void add_named_kinds();
    void add_wires();

    const Session& session_;
    NetNames net_names_;
    CircuitNames names_;
    signal::Blocks blocks_;
    signal::PortRoles port_roles_;
    std::vector<std::string> caveats_;
};

// One question about signals, inside Session::with_signals
class SignalQuestion {
  public:
    explicit SignalQuestion(Signals& signals)
        : signals_(signals), drivers_(signals.blocks(), signals.circuit().root_cell),
          flat_(drivers_.flat()) {}

    Signals& signals() { return signals_; }
    signal::Drivers& drivers() { return drivers_; }
    signal::Flat& flat() { return flat_; }

    // The instance `path`; empty: the root
    bool find_instance(std::string_view path, signal::Place& at, QueryError& error);
    // The net that `name` names in the instance `scope_path`, which is `scope`, or below it
    // (`x1.n`), or else from the root. `notes`: how the name was read, when that needs saying
    bool find_net(std::string_view scope_path, signal::Place scope, std::string_view name,
                  signal::Net& net, std::vector<std::string>& notes, QueryError& error);

    // The nodes of the net in an instance: those that its lines and its ports have there. More than
    // one when two ports lead to it
    std::vector<NodeId> nodes_in(signal::Place at, signal::Net net);
    struct Level {
        signal::Place at = 0;
        std::vector<NodeId> nodes;
    };
    // Where the net is in the instance `scope` and below: at its home, and in the instances above
    // whose lines name it there (`V1 Xb.vreg 0 1`). A net that comes in from outside is at its
    // nodes in `scope`.
    std::vector<Level> levels_in(signal::Net net, signal::Place scope);
    // Whether the instance is `above` or one in it
    bool is_in(signal::Place at, signal::Place above) const;
    // The other names of the net at its home, where wires join them
    std::vector<std::string> other_names(signal::Net net) const;

    // The names that the answers show: from the root, and before them the name that the session has
    // for it (Root::name)
    std::string name_of(signal::Net net) const;
    std::string path_of(signal::Place at) const;
    // That of a node as a line of the instance names it, and not from the root
    std::string local_name(signal::Place at, NodeId node);
    // The full name of what the node, a port, is outside of the instance, as the lines name it
    // there
    std::string outer_name(signal::Place at, NodeId node);
    // `x1.xinv.a` of an instance, `x1.m3.g` of a device
    std::string name_of(const signal::PinAt& pin) const;
    // Of the line of a pin: `x1.m3`, and alone `m3`
    std::string line_path(const signal::PinAt& pin) const;
    std::string line_name(const signal::PinAt& pin) const {
        return signals_.line_name(flat_.cell_id(pin.place), pin.line);
    }
    std::string pin_name(const signal::PinAt& pin) const {
        return signals_.pin_name(flat_.cell_id(pin.place), pin.line, pin.pin);
    }
    std::string model_of(const signal::PinAt& pin) const {
        return signals_.model_of(flat_.cell_id(pin.place), pin.line);
    }
    // Whether the pin is that of an instance of a cell that is more than one device
    bool is_of_cell(const signal::PinAt& pin) const;

  private:
    bool find_in(std::string_view scope_path, signal::Place scope, std::string_view name,
                 signal::Net& net, std::vector<std::string>& notes, QueryError& error);
    void find_in_pieces(std::string_view path, signal::Place& at, NodeId& node);
    bool find_written(std::string_view scope_path, std::string_view name, signal::Place& at,
                      NodeId& node, std::vector<std::string>& notes, QueryError& error);
    signal::Place place_at(signal::Place from, const Way& way);

    Signals& signals_;
    signal::Drivers drivers_;
    signal::Flat& flat_; // that of the drivers
};

} // namespace spice::query
