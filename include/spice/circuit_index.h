// The look-ups of a Circuit: the node, the instance or the device that has a
// full name, and the pins on a node.
//
//     CircuitIndex index(circuit);
//     FlatNode out = 0;
//     if (index.find_node("x1.x2.out", out)) {
//         index.for_each_pin(out, [&](const Instance& at, const Device& d, std::size_t pin) {
//             at.full_name(d.name());        // `X1.X2.M1`, with `out` at d.nodes[pin]
//         });
//     }
//
// The index takes memory, so it is not a part of the Circuit: about 12 bytes for
// each name of the cells, 8 for each pin and 4 for each node, where the `.global`
// nets are nodes of each cell. It is made of the cells, not of the instances. No
// look-up changes it, so threads can share it. The Circuit must outlive it, and must
// stay as it is.
//
// The names are those that HSPICE finds, in any letter case (golden/NOTES.md,
// "Instance, element and node names"). One name can fit two instances, since a name
// can hold a `.`: then the instance that HSPICE makes first has it.
#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string_view>

#include "spice/circuit.h"

namespace spice {

class CircuitIndex {
  public:
    explicit CircuitIndex(const Circuit& circuit);
    ~CircuitIndex();

    // The node of a full name, the inverse of Circuit::node_name; false when none has it.
    // The ground has all its names (`gnd`), and `x1.p` with a port `p` is the node that the
    // port joins. `x1.vdd` is not the `.global` net `vdd`, as in HSPICE (`global_from_outside`),
    // and the name that a `.connect` replaced is no node (`ic_connect`).
    bool find_node(std::string_view name, FlatNode& found) const;

    // The instance of the path `X1.X2`, the root for an empty one; false when none has it
    bool find_instance(std::string_view path, Instance& found) const;

    // The device `X1.X2.M3` and the instance that holds it, or null. The kind of its line tells
    // the type and the list (`RecordKind::Mosfet`: a MosfetDevice of Cell::mosfets).
    const Device* find_device(std::string_view name, Instance& at) const;

    // Calls `f` with each pin on `node`, a number below Circuit::node_count(): the instance, its
    // device, and the place in Device::nodes. The pins of a black box are pins too, and so are
    // the controlling nodes of an E or G line. A node that only an expression reads (`v(a)`) has
    // none there. In an instance, the devices come first, then the instances in it.
    // The time follows the number of the pins and the depth of the hierarchy, and for the ground
    // and a `.global` net also the number of the cells and their calls.
    void for_each_pin(
        FlatNode node,
        const std::function<void(const Instance&, const Device&, std::size_t)>& f) const;

  private:
    struct Tables;
    std::unique_ptr<Tables> tables_;
};

} // namespace spice
