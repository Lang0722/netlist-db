// The circuit: a netlist with its hierarchy expanded into flat lists of
// instances, nodes, devices (values computed) and model cards. Names and lines
// are views of the deck: the Deck and the Netlist must outlive the Circuit.
// Rules measured on HSPICE: golden/NOTES.md, "Nodes and nets".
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

// Indexes into the lists of a Circuit
using NodeId = std::uint32_t;     // in Circuit::nodes
using InstanceId = std::uint32_t; // in Circuit::instances
using ModelId = std::uint32_t;    // in Circuit::models

constexpr NodeId kGround = 0;
constexpr InstanceId kTopInstance = 0;
// No model, or a node that the line does not give
constexpr std::uint32_t kNoId = 0xFFFFFFFFu;

// The top level, or one instance of a subckt
struct Instance {
    InstanceId parent = kTopInstance; // the top level is its own parent
    std::string_view name;            // of its X line (`X1`); empty for the top level
    const SubcktDef* def = nullptr;   // null for the top level of the netlist
    // The `m` of its X line times the `m` of every instance above
    double m = 1;
};

struct Node {
    InstanceId instance = kTopInstance;
    std::string_view name; // in that instance, as first written
};

// A parameter of a device or of a model card, as a number
struct Param {
    std::string_view name; // as written
    double value = 0;
};

// A run of items in Circuit::params, values, control_nodes or control_sources
struct Slice {
    std::uint64_t first = 0;
    std::uint32_t count = 0;
};

// A model card that a device uses, with its parameters computed at the level
// that defines the card. Each distinct set of values of a card in a subckt is
// a ModelCard of its own, shared by the instances that have it.
struct ModelCard {
    const Item<Model>* card = nullptr;
    // In the order of the card, without those that cannot be computed. Of a
    // parameter given twice, HSPICE uses the first.
    Slice params;

    std::string_view name() const { return card->text((*card)->name); }
    ModelType type() const { return (*card)->type; }
};

// ---------------------------------------------------------------- devices
//
// The plain names (`Mosfet`, `Diode`) are the lines of the parse tree (tree.h).

struct Device {
    const ElementLine* line = nullptr;
    InstanceId instance = kTopInstance; // the instance that holds its line
    // Its `m` times the `m` of its instance
    double m = 1;
    // The `key=value` parameters of its line in line order, and the values
    // given by place under the name of the place (`tc1`, `ad`, `area`);
    // without those that cannot be computed.
    Slice params;

    std::string_view name() const { return line->name(); }
};

// R, C and L lines
struct TwoTerminalDevice : Device {
    NodeId n1 = kGround;
    NodeId n2 = kGround;
    ModelId model = kNoId;
    // The resistance, capacitance or inductance of the line. False: the
    // model gives it from the parameters.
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
    // The function of time as written, not computed: its name (`pulse`,
    // `pwl`, `sin`; empty without one) and the text of its arguments.
    std::string_view function;
    std::string_view function_args;
};
struct VoltageSourceDevice : SourceDevice {};
struct CurrentSourceDevice : SourceDevice {};

struct MosfetDevice : Device {
    // Drain, gate, source, bulk, then the other nodes of the line. The
    // first `node_count` (3 to 7) are given; the others are kNoId.
    std::array<NodeId, 7> nodes{kNoId, kNoId, kNoId, kNoId, kNoId, kNoId, kNoId};
    std::uint8_t node_count = 0;
    // kNoId when no model could be chosen (see Circuit::problems)
    ModelId model = kNoId;
    // The length and width the model was chosen for, in meters (after
    // `.option scale`), and the number of fingers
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

// A line of another letter (J, T, W, ...): kept as written in `line`, joins no
// node (its nodes are not known), and is a problem of the circuit.
struct OtherDevice : Device {
    char letter = '?'; // in lower case
};

// ---------------------------------------------------------------- circuit

struct ElabProblem {
    bool is_error = true; // false: a warning
    // The line it is about, with the path of its instance (`Xa.Xb.M1`);
    // `if` for an `.if` block, `connect` for a `.connect` statement; empty
    // when it is about the whole circuit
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
    std::uint64_t errors = 0; // all of them, also those not kept
    std::uint64_t warnings = 0;
    // The reads where HSPICE can use another value (see FarRead)
    std::vector<FarRead> far_reads;

    std::uint64_t device_count() const;

    const Param* begin(Slice slice) const { return params.data() + slice.first; }
    const Param* end(Slice slice) const { return begin(slice) + slice.count; }
    // The parameter `name` (any letter case) of `slice`, or null. Of a name
    // given twice: the first one when `first`, else the last one.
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
    // Not empty: elaborate one instance of this top-level subckt, with its
    // default parameters; its ports are nodes under their own names.
    std::string_view subckt;
    // The walk stops with an error at this many devices: a few megabytes of
    // netlist can expand past memory (about 400 bytes per MOSFET, so 8 GB).
    std::uint64_t max_devices = 20'000'000;
};

// Expands `netlist` into `circuit`. False when `options.subckt` names no
// top-level subckt; any other trouble goes to `circuit.problems` and the rest
// of the circuit is still built.
bool elaborate(const Netlist& netlist, const ElabOptions& options, Circuit& circuit);

} // namespace spice
