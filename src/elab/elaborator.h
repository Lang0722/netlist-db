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
#include "elab/circuit_names.h"
#include "elab/element_values.h"
#include "elab/problem_list.h"
#include "hier/cells.h"
#include "netlist/connect.h"
#include "netlist/level_nets.h"
#include "spice/circuit.h"
#include "text/name_table.h"

namespace spice {

class Elaborator : public CellWalk {
  public:
    // Fills `circuit` as the walk runs, once: from `run` to `finish`.
    Elaborator(const Netlist& netlist, const ElabOptions& options, Circuit& circuit);
    void finish(const SubcktDef* root, const ElabOptions& options);

  protected:
    void enter() override;
    void element(const ElementLine& line) override;
    void subckt_line(const ElementLine& line, const SubcktDef* def) override;
    void passed(const ElementLine& line, const ParamScope& child) override;
    void called(const ElementLine& line, CellId id) override;
    void not_followed(const ElementLine& line, const CallError& why) override;
    void failed_condition(const ConditionError& failed) override;
    void leave() override;

  private:
    // A level that the walk is reading
    struct Frame {
        Cell cell;
        std::vector<const ElementLine*> lines; // in the order read
        // Its ports and the nodes that its lines name, by `node_key`
        std::unordered_map<std::string, NodeId> nodes;
        // What its `.connect` statements join
        ConnectJoins joins;
        // Of the calls, for the names in instances: made at the end of the level
        NameTable calls;
        ProblemList::OfLevel problems;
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
    const NameTable& calls_of(Frame& frame);
    bool find_inner_node(Frame& frame, std::string_view path, PathNode& found);
    bool find_inner_inductor(Frame& frame, std::string_view path, FlatInductor& found);

    // The `.ic` and `.nodeset` lines (start_voltages.cc)
    void read_named_voltages();
    void start_voltages();
    void start_voltage(StartVoltage given);
    void voltage_problem(const StartVoltage& given, bool is_error, const std::string& what);
    void unused_named_voltages();

    void analyses(const ElabOptions& options);
    void read_unreached(const SubcktDef* root);

    void connect();
    void connect_problem(const ConnectProblem& problem, const Item<Connect>& statement);

    // Problems of a line or a statement of the level being read
    using Kind = ElabProblem::Kind;
    void error(Kind kind, const ElementLine& line, std::string message);
    void warning(Kind kind, const ElementLine& line, std::string message);
    void value_error(const ElementLine& line, std::string_view value, const EvalError& error);
    void add_problem(Kind kind, bool is_error, const ElementLine& line, std::string_view value,
                     std::string message);
    void statement_problem(Kind kind, bool is_error, const SourceFile* file, Span at,
                           std::string message);
    void level_problem(ElabProblem problem);
    void add_to_level(ElabProblem problem);
    // Of the whole circuit: it counts once
    void circuit_problem(Kind kind, bool is_error, const SourceFile* file, Span at,
                         std::string message);

    // Values, parameters and models
    void start(Device& device, const ElementLine& line);
    bool compute(Device& device, const ElementValue& value, double& out);
    void add_param(Device& device, const ElementValue& value);
    void add_param_or_word(Device& device, const ElementValue& value);
    void add_key(Device& device, const ElementValue& value);
    ModelId model(const ElementLine& line, std::string_view name);
    ModelId card_id(const ElementLine& line, const Item<Model>& card, std::size_t level);
    ModelId no_card(const ElementLine& line, std::string_view name);

    // One function for each kind of line (devices.cc)
    void passive(const ElementLine& line, std::vector<PassiveDevice>& list);
    void source(const ElementLine& line, std::vector<SourceDevice>& list);
    void dc_at_t0(SourceDevice& device);
    void mosfet(const ElementLine& line);
    void selection_error(const ElementLine& line, const SelectError& why);
    void model_element(const ElementLine& line, std::vector<Device>& list);
    void controlled_source(const ElementLine& line);
    void mutual_inductor(const ElementLine& line);
    void multiport(const ElementLine& line);
    ModelId undefined_callee(const ElementLine& line);
    // What the F, H and K lines name, when the level ends: a line can name a
    // source that comes later.
    void bind_sources(Cell& cell);
    void bind_inductors(Frame& frame);
    void check_multipliers(const Cell& cell);
    void check_names(const std::vector<const ElementLine*>& lines);

    const Netlist& netlist_;
    Circuit& circuit_;
    std::vector<Frame> frames_; // of the levels being read, the root first
    std::uint64_t lines_ = 0;   // read so far
    std::uint64_t max_lines_;   // to read
    bool is_reached_ = true;    // false: `read_unreached` runs
    // The definitions of the instances from the root, when `read_unreached` runs
    std::unordered_set<const SubcktDef*> reached_;
    ProblemList problems_;

    std::map<std::string, NamedVoltages> named_voltages_; // by the `subckt_key`

    const std::vector<std::string_view> more_globals_; // ElabOptions::globals
    GlobalNets globals_;
    std::unordered_map<std::string, NodeId> global_nodes_; // of each name of `globals_`, by key
    CircuitNames cell_names_;
    // For each level of `path()`, the ModelCard of each card computed there
    std::vector<std::unordered_map<const Item<Model>*, ModelId>> cards_;
    // The cards by their contents: instances with the same values share one.
    std::unordered_map<Digest::Value, ModelId, Digest::Hash> shared_cards_;
    // The models without a card, by the kind of the lines that name them and by
    // the name in lower case
    std::map<std::pair<RecordKind, std::string>, ModelId> no_cards_;

    // Kept to reuse their memory
    std::string key_;                     // of the name looked up
    std::vector<std::string_view> names_; // the nodes of the line being read
    ElementValues values_;                // of the line being read
};

// `elaborate` from the definition `root`, also a nested one; null: from the top level
void elaborate_from(const Netlist& netlist, const SubcktDef* root, const ElabOptions& options,
                    Circuit& circuit);

} // namespace spice
