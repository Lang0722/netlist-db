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
#include "netlist/connect.h"
#include "spice/circuit.h"

namespace spice {

class Elaborator : public HierarchyWalk {
  public:
    Elaborator(const Netlist& netlist, const ElabOptions& options, Circuit& circuit);

  protected:
    void enter(const ElementLine* line, const SubcktDef* def) override;
    void element(const ElementLine& line) override;
    void leave(const ElementLine* line) override;
    void problem(std::string_view name, std::string_view word, SelectError error) override;

  private:
    // What is kept for a level while its lines are read.
    struct Frame {
        InstanceId instance = kTopInstance;
        // Its ports and inner nodes, by name in lower case.
        std::unordered_map<std::string, NodeId> nodes;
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
    NodeId node_of(Frame& frame, std::string_view name);
    void join_port(Frame& frame, const SubcktDef& def, std::string_view port, NodeId outer,
                   std::string_view line_name);
    void connect(Frame& frame, const SubcktDef* def);
    void connect_problem(const ConnectProblem& problem, const Item<Connect>& statement,
                         const SubcktDef* def);
    void used_nodes(const ElementLine& line, std::vector<std::string_view>& out);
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
    std::vector<Frame> frames_; // of the levels being read, the top one first
    std::uint64_t devices_ = 0; // made so far: Circuit::device_count()
    std::unordered_map<std::string, NodeId> globals_; // by name in lower case
    std::string key_; // a name in lower case, for a lookup
    ElementValues values_; // of the line being read

    CardFinder finder_;
    // For each level of `path()`, the ModelCard of each card computed there.
    std::vector<std::unordered_map<const Item<Model>*, ModelId>> cards_;
    // The cards of subckts by a hash of their values: instances with the
    // same values share one.
    std::unordered_multimap<std::uint64_t, ModelId> shared_;
};

} // namespace spice
