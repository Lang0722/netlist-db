// The elaboration: a reader of the cell walk that fills a Circuit. Each level
// that the walk reads becomes a Cell; one that is already known is dropped.
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "elab/card_finder.h"
#include "elab/element_values.h"
#include "hier/cells.h"
#include "models/instance_nodes.h"
#include "spice/circuit.h"

namespace spice {

class Elaborator : public CellWalk {
  public:
    // Fills `circuit` as the walk runs, once: from `run` to `finish`.
    Elaborator(const Netlist& netlist, const ElabOptions& options, Circuit& circuit);
    void finish(const Netlist& netlist, const ElabOptions& options);

  protected:
    void enter() override;
    void element(const ElementLine& line) override;
    void subckt_line(const ElementLine& line, const SubcktDef* def) override;
    void called(const ElementLine& line, CellId id) override;
    void problem(const ElementLine* line, SelectError error) override;
    void leave() override;

  private:
    // The ports and the own nodes of a cell by `node_key`, and the places in its lists by the
    // `name_key`
    struct CellNames {
        std::unordered_map<std::string, NodeId> nodes;
        std::unordered_map<std::string, std::uint32_t> calls;
        std::unordered_map<std::string, std::uint32_t> inductors;
    };
    // A level that the walk is reading
    struct Frame {
        Cell cell;
        std::size_t number = 0; // of the levels read, in order
        // Its ports and the nodes that its lines name, by `node_key`
        std::unordered_map<std::string, NodeId> nodes;
        // What its `.connect` statements join
        ConnectJoins joins;
        // The calls and the inductors, for the names in instances: made at the end of the level
        CellNames names;
        std::vector<ElabProblem> problems;
    };
    // The voltages of the lines of the top level that name a subckt (`subckt=`)
    struct NamedVoltages {
        std::vector<StartVoltage> voltages;
        bool has_instance = false; // the walk read an instance of the subckt
    };
    // A node of a cell that a path names: the node `node` of the cell, or one in its instances
    // (`node` is kNoId), counted as Call::first_node
    struct PathNode {
        NodeId node = kNoId;
        FlatNode place = 0;
    };

    bool one_more_line(const ElementLine& line);

    // Nodes
    void add_shared_nodes();
    NodeId node(std::string_view name);
    void place_nodes(Frame& frame);
    void take_inner_nodes(Frame& frame);
    PathNode seen_from_above(const Call& call, PathNode found) const;

    // Names in an instance: `x1.x2.n`
    const CellNames& call_names(Frame& frame);
    const CellNames& names_in(CellId id);
    bool find_node(CellId id, std::string_view name, PathNode& found);
    bool find_inner_node(const Cell& cell, const CellNames& names, std::string_view path,
                         PathNode& found);
    bool find_inductor(const Cell& cell, const CellNames& names, std::string_view name,
                       FlatInductor& found);

    // The `.ic` and `.nodeset` lines (start_voltages.cc)
    void read_named_voltages();
    void start_voltages();
    void start_voltage(StartVoltage given);
    void unused_named_voltages();

    void connect();
    void connect_problem(const ConnectProblem& problem, const Item<Connect>& statement);

    // Problems, of the level being read or of the whole circuit
    void add_problem(bool is_error, std::string_view name, std::string message);
    void error(const ElementLine& line, std::string message);
    void warning(const ElementLine& line, std::string message);
    void circuit_problem(bool is_error, std::string path, std::string message);
    void shared_problem(bool is_error, const ElementLine& line, std::string message);
    void missing_card(const ElementLine& line, std::string message);

    // Values, parameters and models
    void start(Device& device, const ElementLine& line);
    bool compute(Device& device, const ElementValue& value, std::string_view what, double& out);
    void add_param(Device& device, const ElementValue& value);
    void add_param_or_word(Device& device, const ElementValue& value);
    double multiplier(const ElementLine& line);
    ModelId model(const ElementLine& line, std::string_view name);
    ModelId card_id(const ElementLine& line, const Item<Model>& card, std::size_t level);
    ModelId no_card(const ElementLine& line, std::string_view name);

    // One function for each kind of line (devices.cc)
    void passive(const ElementLine& line, std::vector<PassiveDevice>& list);
    void source(const ElementLine& line, std::vector<SourceDevice>& list);
    void dc_at_t0(SourceDevice& device);
    void mosfet(const ElementLine& line);
    void bjt_or_diode(const ElementLine& line, std::vector<Device>& list);
    void controlled_source(const ElementLine& line);
    void mutual_inductor(const ElementLine& line);
    void other(const ElementLine& line);
    void black_box(const ElementLine& line, const SelectError& error);
    ModelId undefined_callee(const ElementLine& line);
    // What the F, H and K lines name, when the level ends: a line can name a
    // source that comes later.
    void bind_sources(Cell& cell);
    void bind_inductors(Frame& frame);
    void check_lines(const Cell& cell);

    const Netlist& netlist_;
    Circuit& circuit_;
    std::vector<Frame> frames_; // of the levels being read, the root first
    std::size_t levels_ = 0;    // read so far
    std::uint64_t lines_ = 0;   // read so far
    std::uint64_t max_lines_;   // to read
    // The problems of the cells, by the number of the level first read as it
    std::map<std::size_t, std::pair<CellId, std::vector<ElabProblem>>> problems_;
    std::size_t kept_problems_ = 0;

    std::map<std::string, NamedVoltages> named_voltages_; // by the `subckt_key`

    GlobalNets globals_;
    std::unordered_map<std::string, NodeId> global_nodes_; // of each name of `globals_`, by key
    std::unordered_map<CellId, CellNames> names_in_; // of the cells that a path went into
    CardFinder finder_;
    // For each level of `path()`, the ModelCard of each card computed there
    std::vector<std::unordered_map<const Item<Model>*, ModelId>> cards_;
    // The cards by their contents: instances with the same values share one.
    std::unordered_map<Digest::Value, ModelId, Digest::Hash> shared_cards_;
    // The models without a card, by the kind of the lines that name them and by
    // the name in lower case
    std::map<std::pair<RecordKind, std::string>, ModelId> no_cards_;
    std::unordered_set<std::string> shared_problems_; // the messages, in lower case

    // Kept to reuse their memory
    std::string key_;                     // of the name looked up
    std::vector<std::string_view> names_; // the nodes of the line being read
    ElementValues values_;                // of the line being read
};

} // namespace spice
