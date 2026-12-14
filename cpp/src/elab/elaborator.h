// The elaboration: a reader of the walk down the hierarchy that fills a
// Circuit.
//
// The walk tells each level and each line (hier/walk.h). For a level, the
// Elaborator makes an Instance and a table of its node names; for a line,
// a device (devices.cc).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "elab/card_finder.h"
#include "hier/walk.h"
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
    // What is kept for a level while its lines are read
    struct Frame {
        InstanceId instance = kTopInstance;
        // Its ports and the nodes it has inside, by name in lower case
        std::unordered_map<std::string, NodeId> nodes;
        // Its V sources and its inductors, as places of their lists, by
        // name in lower case: F, H and K lines name them
        std::unordered_map<std::string, std::uint32_t> voltage_sources;
        std::unordered_map<std::string, std::uint32_t> inductors;
        // Its F, H and K lines, as places of their lists. They are bound
        // when the level ends: a line can name a source that comes later.
        std::vector<std::uint32_t> by_current;
        std::vector<std::uint32_t> mutual;
    };

    // --- levels and nodes (elaborator.cc)
    void add_global_nodes();
    NodeId node(std::string_view name);
    NodeId node_of(Frame& frame, std::string_view name);
    void join_port(Frame& frame, const SubcktDef& def, std::string_view port, NodeId outer,
                   std::string_view line_name);
    void bind_sources(const Frame& frame, ControlledSourceDevice& device);
    void bind_inductors(const Frame& frame, MutualInductorDevice& device);

    // --- problems
    void add_problem(bool is_error, std::string_view name, std::string message);
    void error(const ElementLine& line, std::string message);
    void warning(const ElementLine& line, std::string message);

    // --- values, parameters and models (elaborator.cc)
    bool compute(const ElementLine& line, ValueRef value, std::string_view what, double& out);
    void place(std::string_view name, ValueRef value) { placed_.emplace_back(name, value); }
    void finish(Device& device, const ElementLine& line, const std::vector<KeyValue>& params);
    double multiplier(const ElementLine& line, const std::vector<KeyValue>& params,
                      const ParamScope& scope);
    bool names_model(std::string_view name, ModelType type);
    ModelId model(const ElementLine& line, std::string_view name, ModelType type,
                  ModelType other_type);
    ModelId card_id(const ElementLine& line, const Item<Model>& card, std::size_t level);
    ModelId shared_card(const Item<Model>& card, Slice params);

    // --- one function for each kind of line (devices.cc)
    template <class T>
    T two_terminal(const ElementLine& line, ModelType type);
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
    // The global nodes by name in lower case
    std::unordered_map<std::string, NodeId> globals_;
    std::string key_; // (a name in lower case, for a lookup)
    // The values that the line being read gives by place, until `finish`
    std::vector<std::pair<std::string_view, ValueRef>> placed_;

    CardFinder finder_;
    // For each level of `path()`, the ModelCard of each card computed
    // there
    std::vector<std::unordered_map<const Item<Model>*, ModelId>> cards_;
    // The ModelCards of the cards of subckts, by a hash of their values:
    // instances with the same values share one
    std::unordered_multimap<std::uint64_t, ModelId> shared_;
};

} // namespace spice
