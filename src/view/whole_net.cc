// A net after the layout. An extraction cuts it into pieces, each of them a node with a name of its
// own, and its resistors and capacitors are the wires between them. Here are the pieces together:
// what is on the net of the schematic, in all levels, without these wires.
#include <algorithm>

#include "elab/circuit_names.h"
#include "query/net_tally.h"
#include "query/patterns.h"
#include "query/signals.h"
#include "view/navigator.h"

namespace spice::view {

using query::SignalQuestion;
using signal::Does;
using std::size_t;
using std::string;
using std::string_view;

namespace {

constexpr size_t kMostCuts = 5;      // levels whose pieces are told
constexpr size_t kMostPieces = 1000; // of one level; names that are alike become one

// Whether an extraction wrote one of the cells
bool has_extraction(const signal::CellTables& tables) {
    for (size_t id = 0; id < tables.circuit().cells.size(); ++id) {
        if (tables.wires(static_cast<CellId>(id)).has_pieces) return true;
    }
    return false;
}

} // namespace

class PieceWalk {
  public:
    PieceWalk(Navigator& in, SignalQuestion& question, size_t most)
        : in_(in), q_(question), tables_(question.signals().tables()), tally_(question.signals()),
          most_(most) {}

    // A level where pieces of the net are
    struct Cut {
        string path;
        string net; // its name there
        std::vector<string> pieces;
    };

    // What is on the net of `node` in an instance and below it. `cell`: the one that the Navigator
    // has for it, whose lines have the same numbers; `is_cut`: the instance above is a Cut, or is
    // in one
    void add(signal::Place at, const Cell& cell, NodeId node, bool is_cut) {
        const CellId id = q_.flat().cell_id(at);
        node = tables_.net_of(id, node);
        if (!is_cut && tables_.wires(id).has_pieces) is_cut = add_cut(at, cell, node);
        const signal::CellTable& table = tables_[id];
        const auto shared = static_cast<std::uint32_t>(tables_.shared());
        const string path = q_.path_of(at);
        std::vector<std::pair<std::uint32_t, NodeId>> below; // calls to go into
        tables_.for_each_pin(id, node, [&](std::uint32_t line, std::uint32_t pin) {
            if (line < table.devices) return add_device(id, path, cell, line, pin);
            const Call& call = cell.calls[line - table.devices];
            const string_view kind = in_.devices_.kind_of(call);
            // (a cell that is one device has its pins by their places, another one by its nodes)
            const bool is_node = table.kinds[line].does == Does::Cell;
            if (kind.empty()) {
                below.emplace_back(line - table.devices, is_node ? pin : shared + pin);
            } else if (const std::uint32_t place = is_node ? pin - shared : pin;
                       place < call.nodes.size()) {
                add_row({path, &cell, call.line, in_.circuit_.cells[call.cell].def, kind, place,
                         call.nodes.size(), call.nodes[place]});
            }
        });
        for (const auto& [number, inner] : below) {
            if (is_more_) return;
            const signal::Place child = q_.flat().child(at, number);
            const query::NetTally::Tally& all = tally_.of(q_.flat().cell_id(child), inner);
            if (all.pins == 0 && all.wires == 0) continue;
            add(child, in_.circuit_.cells[cell.calls[number].cell], inner, is_cut);
        }
    }

    bool has_wires() const { return cut_count_ + resistors_ + capacitors_ > 0; }

    void write(JsonWriter& out) const {
        in_.write_ends(out, counts_, rows_);
        if (is_more_) out.boolean("isMore", true);
        out.number("cutCount", cut_count_);
        out.key("cuts");
        out.begin_array();
        for (const Cut& cut : cuts_) {
            out.begin_object();
            out.string("path", cut.path);
            out.string("net", cut.net);
            out.key("pieces");
            out.begin_array();
            for (const string& piece : query::name_patterns(cut.pieces)) out.string(piece);
            out.end_array();
            out.end_object();
        }
        out.end_array();
        out.key("wires");
        out.begin_object();
        out.number("resistors", resistors_);
        out.number("capacitors", capacitors_);
        out.real("farads", farads_);
        out.end_object();
    }

  private:
    void add_row(Navigator::PinRow row) {
        if (is_more_) return;
        const End end = end_of(row.kind, row.pin);
        ++counts_[end];
        rows_[end].push_back(std::move(row));
        is_more_ = ++total_ > most_;
    }

    void add_device(CellId id, const string& path, const Cell& cell, std::uint32_t line,
                    std::uint32_t pin) {
        const Device& device = device_at(cell, line);
        if (tables_.is_wire(id, line)) {
            if (pin == 0) ++resistors_;
            return;
        }
        if (tables_.is_stray(id, line)) {
            ++capacitors_;
            farads_ += static_cast<const PassiveDevice&>(device).value * device.m;
            return;
        }
        const string_view kind = in_.devices_.kind_of(device);
        // (behind the nodes come the nets that only the value of the line reads)
        if (kind.empty() || pin >= device.nodes.size()) return;
        add_row(
            {path, &cell, device.line, nullptr, kind, pin, device.nodes.size(), device.nodes[pin]});
    }

    // False: the net is whole in this instance
    bool add_cut(signal::Place at, const Cell& cell, NodeId node) {
        const std::vector<NodeId>& net_of = tables_.wires(q_.flat().cell_id(at)).net_of;
        Cut cut;
        cut.net = q_.local_name(at, node);
        const size_t own = tables_.shared() + cell.ports + cell.nodes.size();
        for (NodeId k = 0; k < std::min(own, net_of.size()); ++k) {
            if (net_of[k] != node) continue;
            string name = in_.net_name(cell, k);
            if (name != cut.net) cut.pieces.push_back(std::move(name));
            if (cut.pieces.size() == kMostPieces) break;
        }
        if (cut.pieces.empty()) return false;
        ++cut_count_;
        if (cuts_.size() < kMostCuts) {
            cut.path = q_.path_of(at);
            cuts_.push_back(std::move(cut));
        }
        return true;
    }

    Navigator& in_;
    SignalQuestion& q_;
    const signal::CellTables& tables_;
    query::NetTally tally_;
    const size_t most_;
    size_t total_ = 0;
    bool is_more_ = false;
    Ends counts_{};
    Navigator::PinRows rows_;
    std::vector<Cut> cuts_;
    Count cut_count_ = 0, resistors_ = 0, capacitors_ = 0;
    double farads_ = 0;
};

string Navigator::whole_net(string_view path, string_view name, size_t most) {
    string rest;
    const query::Session& session = signals_at(path, rest);
    return session.with_signals([&](query::Signals& signals) -> string {
        if (!has_extraction(signals.tables())) return "{}";
        SignalQuestion question(signals);
        signal::Place scope = 0;
        signal::Net net = 0;
        query::QueryError error;
        std::vector<string> notes;
        if (!question.find_instance(rest, scope, error) ||
            !question.find_net(rest, scope, name, net, notes, error)) {
            return error_text(error.message);
        }
        PieceWalk walk(*this, question, most);
        for (const SignalQuestion::Level& level : question.levels_in(net, 0)) {
            Place at;
            if (!find_place(question.path_of(level.at), at)) continue;
            for (const NodeId node : level.nodes) walk.add(level.at, *at.cell, node, false);
        }
        if (!walk.has_wires()) return "{}";
        const signal::Place home = question.flat().home(net);
        const NodeId node = question.flat().node(net);
        JsonWriter out;
        out.begin_object();
        out.string("whole", question.name_of(net));
        out.string("name", question.local_name(home, node));
        out.string("home", question.path_of(home));
        out.string("kind", node == kGround                       ? "ground"
                           : node < circuit_.shared_nodes.size() ? "global"
                           : question.flat().leads_outside(net)  ? "pin"
                                                                 : "net");
        walk.write(out);
        out.end_object();
        return out.take();
    });
}

bool Navigator::find_cut_net(string_view path, string_view name, string& at, string& own) {
    string rest;
    const query::Session& session = signals_at(path, rest);
    return session.with_signals([&](query::Signals& signals) {
        if (!has_extraction(signals.tables())) return false;
        SignalQuestion question(signals);
        signal::Place scope = 0;
        signal::Net net = 0;
        query::QueryError error;
        std::vector<string> notes;
        if (!question.find_instance(rest, scope, error) ||
            !question.find_net(rest, scope, name, net, notes, error)) {
            return false;
        }
        const signal::Place home = question.flat().home(net);
        at = question.path_of(home);
        own = question.local_name(home, question.flat().node(net));
        return true;
    });
}

} // namespace spice::view
