// The circuit: what a netlist describes once its hierarchy is expanded.
//
//     spice::Deck deck = spice::parse_deck({"top.sp"});
//     spice::Netlist netlist = spice::build_netlist(deck);
//     spice::Circuit circuit;
//     spice::elaborate(netlist, spice::ElabOptions(), circuit);
//     for (const spice::MosfetDevice& m : circuit.mosfets) { ... }
//
// A netlist is a hierarchy: an X line makes an instance of a subckt, whose
// lines can be X lines again. The circuit is flat. `elaborate` follows
// every X line and gives:
//
// - the instances: the top level and each instance of a subckt, as a tree;
// - the nodes: the ground, the nodes of the top level, and the nodes that
//   each instance has inside;
// - the devices, one list for each kind (resistors, MOSFETs, ...). A
//   device has its nodes, its values and parameters as numbers (computed
//   with the parameters of its instance), and its model;
// - the model cards that the devices use, with their parameters as
//   numbers.
//
// This is where the front end stops. What a simulator does with a device
// is not here: no current, charge or derivative is computed (the device
// equations), and nothing is written into a matrix. The lists below are
// the input of that code.
//
// Nothing of the netlist is copied: a name is a view of the text of a
// file, and a device points at its line. So the Deck and the Netlist must
// live as long as the Circuit.
//
// Names and nodes follow HSPICE:
//
// - Names do not tell upper case from lower case.
// - `0`, `gnd`, `gnd!` and `ground` are the ground, at every level.
// - A node named on a `.global` line of the top level is one node at
//   every level, unless a subckt has a port of that name.
// - A port of a subckt is the node that the X line gives at its place.
// - Any other node of a subckt is a node of its own in each instance. Its
//   full name has the path of the instance: `x1.x2.n`.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "spice/eval.h"
#include "spice/netlist.h"

namespace spice {

// Places in the lists of a Circuit
using NodeId = std::uint32_t;     // in Circuit::nodes
using InstanceId = std::uint32_t; // in Circuit::instances
using ModelId = std::uint32_t;    // in Circuit::models

constexpr NodeId kGround = 0;
constexpr InstanceId kTopInstance = 0;
// The place of nothing: no model, a node that the line does not give
constexpr std::uint32_t kNoId = 0xFFFFFFFFu;

// One level of the expanded hierarchy: the top level, or one instance of a
// subckt
struct Instance {
    InstanceId parent = kTopInstance; // (the top level is its own parent)
    std::string_view name;            // of its X line (`X1`); empty for the top level
    const SubcktDef* def = nullptr;   // its subckt; null for the top level of the netlist
    // How many of it stand in parallel: the `m` of its X line, times the
    // `m` of every instance above
    double m = 1;
};

struct Node {
    InstanceId instance = kTopInstance; // the instance that has it inside
    std::string_view name;              // in that instance, as first written
};

// A parameter of a device or of a model card, as a number
struct Param {
    std::string_view name; // as written
    double value = 0;
};

// Some items in a row in a list of the Circuit: the parameters of a
// device in Circuit::params, the numbers of a source in Circuit::values
struct Slice {
    std::uint64_t first = 0;
    std::uint32_t count = 0;
};

// A model card that a device uses, with its parameters computed at the
// level that defines the card. A card of a subckt can have other values
// in each instance: each set of values is a ModelCard of its own, and the
// instances with the same values share one.
struct ModelCard {
    const Item<Model>* card = nullptr;
    // In the order of the card. (Of a parameter given twice, HSPICE uses
    // the first.) A parameter that cannot be computed is not here.
    Slice params;

    std::string_view name() const { return card->text((*card)->name); }
    ModelType type() const { return (*card)->type; }
};

// ---------------------------------------------------------------- devices
//
// A device is called `...Device` here: the plain names (`Mosfet`, `Diode`)
// are the lines of the parse tree (tree.h).

// What every device has
struct Device {
    const ElementLine* line = nullptr;
    InstanceId instance = kTopInstance; // the instance that holds its line
    // How many of it stand in parallel: its `m`, times the `m` of its
    // instance
    double m = 1;
    // The `key=value` parameters of its line, in the order of the line,
    // and the values that the line gives by place, under the name of the
    // place (`tc1`, `ad`, `area`). A parameter that cannot be computed is
    // not here.
    Slice params;

    // The name of its line (`M1`)
    std::string_view name() const { return line->name(); }
};

// R, C and L lines
struct TwoTerminalDevice : Device {
    NodeId n1 = kGround;
    NodeId n2 = kGround;
    ModelId model = kNoId;
    // The resistance, capacitance or inductance of the line. Without one
    // (`has_value` false), the model gives it, from the parameters.
    bool has_value = false;
    double value = 0;
};
struct ResistorDevice : TwoTerminalDevice {};
struct CapacitorDevice : TwoTerminalDevice {};
struct InductorDevice : TwoTerminalDevice {};

// V and I lines
struct SourceDevice : Device {
    NodeId n1 = kGround; // `n+`
    NodeId n2 = kGround; // `n-`
    double dc = 0;
    bool has_ac = false;
    double ac_mag = 0;
    double ac_phase = 0;
    // The function of time, as written: its name (`pulse`, `pwl`, `sin`;
    // empty without one) and the text of its arguments. Its values are
    // not computed yet.
    std::string_view function;
    std::string_view function_args;
};
struct VoltageSourceDevice : SourceDevice {};
struct CurrentSourceDevice : SourceDevice {};

struct MosfetDevice : Device {
    // The drain, the gate, the source and the bulk, then the other nodes
    // of the line. `node_count` of them are given (3 to 7): the others are
    // kNoId.
    std::array<NodeId, 7> nodes{kNoId, kNoId, kNoId, kNoId, kNoId, kNoId, kNoId};
    std::uint8_t node_count = 0;
    // kNoId when no model could be chosen (see Circuit::problems)
    ModelId model = kNoId;
    // The length and the width that the model was chosen for, in meters
    // (after `.option scale`), and the number of fingers
    double l = 0;
    double w = 0;
    double nf = 1;

    NodeId drain() const { return nodes[0]; }
    NodeId gate() const { return nodes[1]; }
    NodeId source() const { return nodes[2]; }
    NodeId bulk() const { return nodes[3]; }
};

struct BjtDevice : Device {
    NodeId collector = kGround;
    NodeId base = kGround;
    NodeId emitter = kGround;
    NodeId substrate = kNoId; // when the line gives it
    ModelId model = kNoId;
};

struct DiodeDevice : Device {
    NodeId anode = kGround;   // `n+`
    NodeId cathode = kGround; // `n-`
    ModelId model = kNoId;
};

// E, F, G and H lines
struct ControlledSourceDevice : Device {
    enum class Form : std::uint8_t {
        Linear,     // one input and its gain
        Poly,       // `poly(n)`: n inputs and the coefficients
        Pwl,        // `pwl(n)`: n inputs and the points of a table
        Behavioral, // an expression (`vol='v(a)*2'`): kept as written in `line`
    };
    char kind = 'E'; // 'E' and 'G': controlled by voltages. 'F' and 'H': by currents
    Form form = Form::Linear;
    NodeId n1 = kGround;
    NodeId n2 = kGround;
    // What controls it. E, G: pairs of nodes, in Circuit::control_nodes
    // (two for each input). F, H: voltage sources, as places of
    // Circuit::voltage_sources, in Circuit::control_sources (kNoId for a
    // source that was not found).
    Slice inputs;
    // In Circuit::values. Linear: the gain. Poly: the coefficients. Pwl:
    // the points, `x` then `y` for each one.
    Slice values;
};

// A K line
struct MutualInductorDevice : Device {
    // The two inductors, as places of Circuit::inductors (kNoId for one
    // that was not found)
    std::uint32_t l1 = kNoId;
    std::uint32_t l2 = kNoId;
    double coupling = 0;
};

// A line of another letter (J, T, W, ...). The parser does not know which
// of its words are nodes: it is kept as written in `line`, and it joins no
// node. Each one is a problem of the circuit.
struct OtherDevice : Device {
    char letter = '?'; // in lower case
};

// ---------------------------------------------------------------- circuit

// Something that `elaborate` found wrong
struct ElabProblem {
    bool is_error = true; // false: a warning
    // The line it is about, with the path of its instance (`Xa.Xb.M1`);
    // `if` for an `.if` block; empty when it is about the whole circuit
    std::string path;
    std::string message;
};

struct Circuit {
    std::vector<Instance> instances; // [kTopInstance] is the top level
    std::vector<Node> nodes;         // [kGround] is the ground

    std::vector<ResistorDevice> resistors;
    std::vector<CapacitorDevice> capacitors;
    std::vector<InductorDevice> inductors;
    std::vector<VoltageSourceDevice> voltage_sources;
    std::vector<CurrentSourceDevice> current_sources;
    std::vector<MosfetDevice> mosfets;
    std::vector<BjtDevice> bjts;
    std::vector<DiodeDevice> diodes;
    std::vector<ControlledSourceDevice> controlled_sources;
    std::vector<MutualInductorDevice> mutual_inductors;
    std::vector<OtherDevice> other_devices;

    std::vector<ModelCard> models;

    // What the Slices point into
    std::vector<Param> params;
    std::vector<double> values;
    std::vector<NodeId> control_nodes;
    std::vector<std::uint32_t> control_sources;

    // The temperature of the circuit, in degrees Celsius (`temper`)
    double temperature = 25;

    // The first problems (at most kMaxProblems), in the order of the walk
    std::vector<ElabProblem> problems;
    std::uint64_t errors = 0;   // how many there are in all
    std::uint64_t warnings = 0;
    // The reads where HSPICE can use another value (see FarRead)
    std::vector<FarRead> far_reads;

    // All the devices of all the kinds
    std::uint64_t device_count() const;

    // The parameters of a device or of a model card
    const Param* begin(Slice slice) const { return params.data() + slice.first; }
    const Param* end(Slice slice) const { return begin(slice) + slice.count; }
    // The parameter `name` (in any letter case) of `slice`, or
    // null. Of a name given twice: the first one when `first`, else the
    // last one.
    const Param* find_param(Slice slice, std::string_view name, bool first = false) const;

    // The path of an instance: `X1.X2`; empty for the top level
    std::string instance_path(InstanceId instance) const;
    // The full name of a node: `X1.X2.n`; `0` for the ground
    std::string node_name(NodeId node) const;
    // The full name of a device: `X1.X2.M1`
    std::string device_path(const Device& device) const;
};

// How many problems a Circuit keeps
constexpr std::size_t kMaxProblems = 1000;

struct ElabOptions {
    // Not empty: the circuit is one instance of this subckt of the top
    // level, with its default parameters. Its ports are nodes of the
    // circuit, under their own names.
    std::string_view subckt;
    // The walk stops, with an error, at this many devices: a netlist of
    // a few megabytes can hold more devices than fit in memory. (Measured
    // on MOSFETs with three parameters: about 400 bytes for each device
    // while the lists grow, so 8 GB at this limit.)
    std::uint64_t max_devices = 20'000'000;
};

// Expands `netlist` into `circuit`. False when `options.subckt` names no
// subckt of the top level. Any other trouble (a subckt that is not
// defined, a value that cannot be computed, a MOSFET with no model) is in
// `circuit.problems`, and the rest of the circuit is still there.
bool elaborate(const Netlist& netlist, const ElabOptions& options, Circuit& circuit);

} // namespace spice
