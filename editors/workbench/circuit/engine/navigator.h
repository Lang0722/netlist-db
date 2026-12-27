// What the circuit view asks about a loaded netlist: a level of the hierarchy by its path, a net
// through all levels, what has a name, and what looks like a mistake. A prototype: it belongs into
// the library, next to the other queries (src/query), which have no answer for a netlist of
// definitions alone.
//
// Such a netlist (a CDL export, a cell library) has no instance at its top level. Its top cells,
// those that no other cell calls, stand there in place of instances, and a path starts with one:
// `TOPCELL.X1.X2`.
//
// A cell that nothing uses has no instance either, but a designer wants to see it. A path to it
// starts with its name in parentheses, which no name of an instance can have: `(OLDCELL).X1`.
#pragma once

#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "elab/circuit_names.h"
#include "kinds.h"
#include "query/json.h"
#include "query/session.h"

namespace view {

using spice::Call;
using spice::Cell;
using spice::CellId;
using spice::Count;
using spice::NodeId;
using spice::Way;
using spice::query::JsonWriter;

// An instance, or a cell that a path starts with
struct Place {
    std::string path;            // `X1.X2`; below a top cell `TOP.X1.X2`
    std::string top;             // the start of such a path: `TOP`, `(OLDCELL)`; empty below the top level
    CellId start = 0;            // the cell where the way starts: the root, or that of `top`
    Way way;                     // the calls that lead to it
    const Cell* cell = nullptr;
};

// A net, in the instance where it is no port: its way from the start of a Place. The ground and a
// global net are at the start.
struct Net {
    Way way;
    NodeId node = spice::kNoId;
};

// How many pins of each kind (End) are on a net
using Ends = std::array<Count, kEnds>;
inline void plus(Ends& sum, const Ends& more) {
    for (std::size_t k = 0; k < kEnds; ++k) sum[k] = spice::add_counts(sum[k], more[k]);
}

// A definition of the netlist. In the circuit it is one cell for each set of parameters.
struct Definition {
    CellId cell = 0;     // the one of the instance `path`
    std::string path;    // its first instance, level by level
    bool is_used = false; // false: the circuit has none of it, and the path starts with `(`
    Count copies = 0;
};

struct Match;
class Results;

class Navigator {
  public:
    explicit Navigator(const spice::query::Session& session);
    ~Navigator();

    // The answers. Each is a JSON text; an error is `{"error": "..."}`.
    std::string children(std::string_view path); // empty: the top level
    std::string cells() const;
    std::string ports() const; // of each cell, in their order, with the defaults of its parameters
    std::string files() const; // all that were read
    // What is on the net `name` of a level, in it, above it and below it: at most `most` pins of a kind
    std::string net(std::string_view path, std::string_view name, std::size_t most);
    // Blocks, devices, nets and cells by a part of the name or a path; `here`: the level that is open
    std::string find(std::string_view text, std::size_t most, std::string_view here);
    std::string uses(std::size_t definition, std::size_t most) const; // the instances of a cell
    // Where to see a cell of the text: its instance that is nearest to the level `here`. Without a
    // name: the level with the element that starts in this line
    std::string cell(std::string_view name, std::string_view file, std::uint32_t line, std::string_view here);
    // The devices in a level and in all below it, at most `most`: those of each cell once
    std::string devices(std::string_view path, std::size_t most);
    std::string content(std::string_view path); // how many devices of each model are in it
    std::string simulation() const; // the analyses, temperatures, parameters and measures
    // The operating points in a listing of HSPICE (results.h). The answers of `children`, `devices` and `checks` then have the
    // values of the one that is open. Without a name: none any more
    std::string results(const std::string& file);
    std::string point(std::size_t number); // opens another one of them
    std::string checks();

  private:
    friend class Changes;
    friend class Finder;
    friend class Results;
    friend class Checker;
    friend class NetWalk;

    const Cell& cell_at(CellId start, const Way& way) const {
        return circuit_.cells[way.empty() ? start : way.back()->cell];
    }
    CellId id_of(const Cell& cell) const { return static_cast<CellId>(&cell - circuit_.cells.data()); }
    std::string name_of(const Cell& cell) const; // of its definition; empty for the top level

    // ---- places and names
    void find_tops();
    void find_definitions();
    bool find_place(std::string_view path, Place& at);
    std::string nearest(std::size_t definition, std::string_view here);
    bool find_net(const Place& at, std::string_view name, Net& net);
    Net home_of(CellId start, Way way, NodeId node) const;
    // `X1.X2.n`, as the simulator names it (below a top cell without its name)
    std::string full_name(CellId start, const Net& net) const;
    std::string_view port_name(const Cell& cell, std::size_t k) const;
    std::string net_name(const Cell& cell, NodeId node) const;
    std::vector<NodeId> port_nodes(const Cell& cell) const;
    std::string top_cells() const;
    struct Below { CellId cell; std::string path; Count copies; };
    std::vector<Below> below(const std::vector<Below>& starts) const;
    bool starts_at(std::string_view path, std::vector<Below>& starts); // false: there is no such level

    // ---- devices
    std::string_view device_in(const Call& call) const; // "" for a block
    std::string_view device_in(const Cell& cell) const; // as its instances are seen
    std::string_view device_in(const Cell& cell, std::size_t pins, bool has_size) const;
    template <class Device> std::string_view device_in(const Device& device) const;
    std::string_view kind_of(const spice::Device& device) const; // `nmos`, `resistor`, `instance` ...
    bool is_pmos(spice::ModelId model) const;
    // `callee`: the cell of an X line, if the netlist has it
    static std::string pin_name(const spice::ElementLine& line, std::string_view kind, std::size_t pin, std::size_t pins, const spice::SubcktDef* callee);
    // Calls `f(line, nodes, kind)` with each device, then with each call: its kind is "" for a block
    template <class F> void for_each_part(const Cell& cell, F f) const;

    // ---- transistors that have to match, see match.h
    std::vector<Match> matches_in(const Cell& cell) const;
    void write_matches(JsonWriter& out, const Cell& cell) const;

    // ---- directions of the ports, see `reach_of`
    std::vector<unsigned> reach_of(const Cell& cell) const;
    void add_written(const Cell& cell, std::vector<unsigned>& ports) const;
    static const char* direction(unsigned reach);
    static char bulks_of(unsigned reach); // 'n' or 'p': a port with bulks of that type only; else 0

    // ---- what is on the nets
    struct CellEnds {
        std::vector<Ends> ports;                    // on each port, in an instance of the cell
        std::unordered_map<std::size_t, Ends> globals; // on the nets of all levels
    };
    void make_ends(); // at the first question about a net
    void read_global_comments();
    // Of an own node of a cell that the comment `*.GLOBAL` of a CDL file names; else kNoGlobal
    static constexpr std::size_t kNoGlobal = ~std::size_t{0};
    std::size_t global_of(const Cell& cell, NodeId node) const;
    NodeId node_of_global(CellId cell, std::size_t global); // kNoId: the cell does not have it

    void write_params(JsonWriter& out, const spice::ElementLine& line) const;
    void write_defaults(JsonWriter& out, const Cell& cell) const;
    const std::string& usual_path(const std::string& path) const;
    void write_place(JsonWriter& out, const spice::SourceFile* file, std::uint32_t line) const;
    // The devices of a cell, and its blocks if they are asked for
    // `at`: the number of the instance in `results_`
    void write_elements(JsonWriter& out, const Cell& cell, bool are_devices_only, std::uint32_t at) const;
    void write_volts(JsonWriter& out, const Cell& cell, std::uint32_t at) const; // of all nets of a level
    void write_element(JsonWriter& out, const Cell& cell, const spice::ElementLine& line, std::string_view kind,
                       const std::vector<NodeId>& nodes, const spice::SubcktDef* callee,
                       const std::vector<unsigned>* ways) const;
    template <class D> void write_values(JsonWriter& out, const Cell& cell, const D& device) const;

    const spice::query::Session& session_;
    const spice::Circuit& circuit_;
    spice::CircuitNames names_;
    std::vector<bool> is_pmos_; // of each model: by its card, else by its name
    std::vector<Count> below_; // the MOSFETs in one instance of each cell
    std::vector<std::size_t> blocks_; // the X lines in each cell but those that stand for one device
    std::vector<Count> copies_;
    std::vector<CellId> tops_; // of a netlist of definitions alone
    std::vector<std::vector<unsigned>> reach_; // of each port of each cell
    std::unordered_map<std::string, CellId> loose_; // `(oldcell)`: those that nothing uses, and no other of them
    std::vector<Definition> definitions_; // those in use first, level by level
    std::vector<std::size_t> definition_of_; // of each cell
    std::vector<CellEnds> ends_; // of each cell
    std::vector<std::string> comment_globals_; // the names after `*.GLOBAL`
    mutable std::unordered_map<std::string, std::string> usual_paths_; // (a disk of the network is slow)
    std::unique_ptr<Results> results_; // null: no listing is open
};

std::string error_text(std::string_view what);

} // namespace view
