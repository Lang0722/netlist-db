// The elaboration: a reader of the hierarchy walk that fills a Circuit, with
// an Instance and its node names for each level and a device for each line.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "elab/card_finder.h"
#include "elab/element_values.h"
#include "hier/walk.h"
#include "models/instance_nodes.h"
#include "spice/circuit.h"

namespace spice {

class Elaborator : public HierarchyWalk {
  public:
    Elaborator(const Netlist& netlist, const ElabOptions& options, Circuit& circuit);

  protected:
    void subckt_line(const ElementLine& line, const SubcktDef* def) override;
    void enter() override;
    void element(const ElementLine& line) override;
    void leave() override;
    void problem(const ElementLine* line, SelectError error) override;

  private:
    // What is kept for a level while its lines are read.
    struct Frame {
        InstanceId instance = kTopInstance;
        // Its ports and the nodes that its lines name, by `node_key`.
        std::unordered_map<std::string, NodeId> nodes;
        // One of its ports is on `0`: the names of ground are in `nodes` too.
        bool has_ground_port = false;
        // What its `.connect` statements join.
        ConnectJoins joins;
        // Indexes in their lists, by name in lower case, for F, H and K lines.
        std::unordered_map<std::string, std::uint32_t> voltage_sources;
        std::unordered_map<std::string, std::uint32_t> inductors;
        // Its F, H and K lines, bound when the level ends: a line can name a
        // source that comes later.
        std::vector<std::uint32_t> by_current;
        std::vector<std::uint32_t> mutual;
    };

    // Levels and nodes.
    void add_global_nodes();
    NodeId node(std::string_view name);
    void connect(const SubcktDef* def);
    void connect_problem(const ConnectProblem& problem, const Item<Connect>& statement,
                         const SubcktDef* def);
    void bind_sources(const Frame& frame, ControlledSourceDevice& device);
    void bind_inductors(const Frame& frame, MutualInductorDevice& device);

    // Problems.
    void add_problem(bool is_error, std::string_view name, std::string message);
    void error(const ElementLine& line, std::string message);
    void warning(const ElementLine& line, std::string message);

    // Values, parameters and models.
    void read_values(const ElementLine& line);
    bool compute(const ElementLine& line, ValueRef value, std::string_view what, double& out);
    void add_param(const ElementLine& line, const ElementValue& value);
    void finish(Device& device, const ElementLine& line, std::uint64_t first_param);
    double multiplier(const ElementLine& line, const ParamScope& scope);
    ModelId model(const ElementLine& line, std::string_view name);
    ModelId card_id(const ElementLine& line, const Item<Model>& card, std::size_t level);
    ModelId shared_card(const Item<Model>& card, Slice params);

    // One function for each kind of line (devices.cc).
    template <class T>
    T two_terminal(const ElementLine& line);
    template <class T>
    T source(const ElementLine& line);
    void mosfet(const ElementLine& line);
    void bjt(const ElementLine& line);
    void diode(const ElementLine& line);
    void controlled_source(const ElementLine& line);
    void mutual_inductor(const ElementLine& line);
    void other(const ElementLine& line);

    const ElabOptions& options_;
    Circuit& circuit_;
    const ElementLine* subckt_line_ = nullptr; // the X line read last
    std::vector<Frame> frames_; // of the levels being read, the top one first
    std::uint64_t devices_ = 0; // made so far: Circuit::device_count()
    GlobalNets globals_;
    std::unordered_map<std::string, NodeId> global_nodes_; // of each name of `globals_`, by key
    // Kept to reuse their memory
    std::string key_;           // of the name looked up
    std::vector<NodeId> outer_; // the nodes of the X line entered
    ElementValues values_; // of the line being read

    CardFinder finder_;
    // For each level of `path()`, the ModelCard of each card computed there.
    std::vector<std::unordered_map<const Item<Model>*, ModelId>> cards_;
    // The cards of subckts by a hash of their values: instances with the
    // same values share one.
    std::unordered_multimap<std::uint64_t, ModelId> shared_;
};

} // namespace spice
