// The names in the instances of a cell: the one reader of a path (`x1.x2.n`). The elaborator finds
// with it what a line names (`V1 Xb.vreg 0 1`, `K1 X1.L1 X2.L1 0.5`), the output plans what a
// `.print` or a `.meas` reads, and a CircuitIndex what has a full name. Rules measured on HSPICE
// (docs/HSPICE.md, "Instance, element and node names"):
//   - A name can hold a `.`, so `x1.x2.n` can go into `x1`, into `x2` in `x1`, and into an instance
//     that is named `x1.x2`. Of two instances with one full name, the one that HSPICE makes first
//     has it: level by level, in a level by the order of the instances above, then by that of the
//     lines (`hier_dotted_collision*`).
//   - An element is in the instance with the longest name that the path starts with, or nowhere
//     (`elem_dotted_name_collision*`, `path_element_dot*`).
//   - A node can be in each of them (`path_node_two_levels`): the first one that has it counts.
//     HSPICE makes one node of two that have one full name (docs/KNOWN_ISSUES.md).
//   - The nodes of an instance are its ports and its own nodes. A port `gnd` has the name `0`
//     (`port_gnd_from_outside`). A `.global` name is none (`global_from_outside`).
#pragma once

#include <cstddef>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "spice/circuit.h"
#include "text/name_table.h"

namespace spice {

// The devices of a cell are counted through its lists, in the order of `for_each_list`.
std::size_t device_count(const Cell& cell);
const Device& device_at(const Cell& cell, std::size_t number);
// Calls `f` with the device as what it is: a MosfetDevice, ...
template <class F>
void with_device(const Cell& cell, std::size_t number, F f) {
    bool is_done = false;
    for_each_list(cell, [&](const auto& list) {
        if (is_done) return;
        if (number < list.size()) {
            is_done = true;
            f(list[number]);
        } else {
            number -= list.size();
        }
    });
}

// The name of a port of a cell, and of a node of it that is none of its instances (NodeId)
std::string_view port_name_at(const Cell& cell, std::size_t port);
std::string_view node_name(const Circuit& circuit, const Cell& cell, NodeId node);

// The ports of the `.subckt` line of a cell, with their nodes in it. Also of a cell where the
// elaboration starts, as at the root and at a subckt that nothing calls (ElabOptions::unreached):
// there they are own nodes, and kNoId when no line is on them.
struct PortNode {
    std::string_view name;
    NodeId node = kNoId;
};
std::vector<PortNode> ports_of(const Circuit& circuit, CellId id);

// The calls that lead from a cell down to an instance in it
using Way = std::vector<const Call*>;

class CircuitNames {
  public:
    // A cell of `circuit` is read when a path goes into it: there can be more of them by then.
    explicit CircuitNames(const Circuit& circuit) : circuit_(circuit) {}

    // What `path` names in the instances of `cell`, with the way to its instance; false or null for
    // nothing. `calls` are the names of the calls of `cell`: the circuit can be without it yet.
    bool find_instance(const Cell& cell, const NameTable& calls, std::string_view path, Way& way);
    // `node`: its number in the cell of its instance
    bool find_node(const Cell& cell, const NameTable& calls, std::string_view path, Way& way,
                   NodeId& node);
    const Device* find_device(const Cell& cell, const NameTable& calls, std::string_view path,
                              Way& way);

    // The same from an instance of the cell `top` of the circuit, with what is in the instance
    // itself: its way is empty. The ground has all its names.
    bool find_instance(CellId top, std::string_view path, Way& way);
    bool find_node(CellId top, std::string_view path, Way& way, NodeId& node);
    const Device* find_device(CellId top, std::string_view path, Way& way);

    // The ground by its name `0`, or a `.global` net; kNoId for nothing
    NodeId shared_node(std::string_view name);

    // What `name` names in the cell `id` itself: a port or an own node, a device. kNoId or null
    // for nothing
    NodeId node_in(CellId id, std::string_view name);
    const Device* device_in(CellId id, std::string_view name);

    // The tables of a cell, and that of the shared nodes, are made at their first use, or by this
    void make_tables(CellId id);
    const NameTable& calls(CellId id);

  private:
    struct CellTables {
        NameTable calls, nodes, devices;
    };
    // An instance whose name starts the path
    struct OnPath {
        const Cell* cell = nullptr;
        const Call* call = nullptr; // that makes it; null for the first one, the cell given
        std::size_t above = 0;      // the one that holds the call
        std::size_t rest = 0;       // where the path goes on, after the `.`
    };

    std::vector<OnPath> instances(const Cell& cell, const NameTable& calls, std::string_view path);
    static Way way_to(const std::vector<OnPath>& all, std::size_t k);
    CellTables& tables(CellId id);

    const Circuit& circuit_;
    std::unordered_map<CellId, CellTables> tables_;
    NameTable shared_nodes_;
};

} // namespace spice
