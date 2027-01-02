// The circuit: a netlist with the values of its devices computed, kept as its
// different cells.
//
// A cell is a subckt with one set of contents. A chip has millions of
// instances of some hundred cells, so each cell is stored once: its devices by
// type, and the calls of the cells in it. The flat circuit is not stored, but
// it can be read: `for_each_instance` goes through the instances, and `node`
// gives the number of a node in the flat circuit.
//
//     .subckt inv a y w=1u          cells[0]  inv with w=1u: 2 copies
//     M1 y a 0 0 nch w=w l=30n      cells[1]  inv with w=2u: 1 copy
//     .ends                         cells[2]  the top level: it calls cells[0]
//     X1 a b inv                              as X1 and X2, cells[1] as X3
//     X2 b c inv
//     X3 c d inv w=2u
//
// A device is what a simulator takes for it (`CKTparam` of ngspice, the
// `InstanceBlock` of Xyce, the `setParameter` of VACASK): its type, its model,
// its nodes by number and its parameters by name.
//
// Names and lines are views of the deck: the Deck and the Netlist must outlive
// the Circuit. Rules measured on HSPICE: docs/HSPICE.md, "Nodes and nets".
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "spice/analysis_plan.h"
#include "spice/count.h"
#include "spice/eval.h"
#include "spice/netlist.h"
#include "spice/output_plan.h"

namespace spice {

using CellId = std::uint32_t;  // in Circuit::cells
using ModelId = std::uint32_t; // in Circuit::models

// A node of a cell. First come the nodes of the whole circuit, the same in
// every cell (Circuit::shared_nodes), then the ports of the cell in the order
// of its `.subckt` line, then its own nodes (Cell::nodes), then the nodes of
// its instances that its lines name (Cell::inner_nodes).
using NodeId = std::uint32_t;
constexpr NodeId kGround = 0;

// A node of the flat circuit: the shared nodes, then the own nodes of each
// instance, in the order of `for_each_instance`
using FlatNode = std::uint64_t;

// No model, or a device that was not found
constexpr std::uint32_t kNoId = 0xFFFFFFFFu;

// An inductor of the flat circuit, counted as the nodes are: a K line can name one of an instance
using FlatInductor = std::uint64_t;
constexpr FlatInductor kNoInductor = ~FlatInductor{0}; // one that was not found

// A parameter of a device or of a model card, as a number
struct Param {
    std::string_view name; // as written
    double value = 0;
};

// A value of a device that only a simulation can compute: it reads `v(...)`,
// `i(...)`, `time` or `hertz`. In `text` every parameter is a number, and the
// `.param` functions are written out: `1000*(1+(0.5*v(a,b)))`. The names in
// `v(...)` and `i(...)` are those of nodes and devices of its cell.
struct Expression {
    std::string_view name; // of the parameter, as in Param
    std::string text;
};

// A model that the lines of the circuit name. With its card: the parameters are
// computed at the level that defines the card, and each different set of values of
// a card in a subckt is a ModelCard of its own. Without one (`card` is null): the
// netlist has none that the lines can use, which is a problem of the circuit.
struct ModelCard {
    const Item<Model>* card = nullptr;
    // As in the card; without one, as the first line that names it has it
    std::string_view name;
    // In the order of the card, without those that cannot be computed. A list of a W, S
    // or SP card is one item for each value, with one name.
    std::vector<Param> params;
    // Of a W, S or SP card, the values that are a word, as written (`modeltype=rlgc`)
    std::vector<Expression> words;

    ModelType type() const { return card == nullptr ? ModelType::Unknown : (*card)->type; }
    // The parameter `name` (any letter case), or null. Of one given twice
    // HSPICE uses the last (deck `card_dup_key`), but the first of a limit of a
    // bin (deck `bin_limit_twice`).
    const Param* param(std::string_view name) const;
};

// ---------------------------------------------------------------- devices
//
// The plain names (`Mosfet`, `Passive`) are the lines of the parse tree (tree.h).

struct Device {
    const ElementLine* line = nullptr;
    // The model that the line names, which can have no card; kNoId: it names none
    ModelId model = kNoId;
    // In the order of the line (kDrain, ... below)
    std::vector<NodeId> nodes;
    // The `m` of its line. The `m` of its instance multiplies it (Instance::m).
    double m = 1;
    // The `key=value` parameters of its line in line order, and the values
    // given by place under the name of the place (`tc1`, `ad`, `area`);
    // without those that cannot be computed. The sizes are those after
    // `.option scale`: meters and square meters. A list (`poly` of a C or L line, `reluctance=`
    // of an L line, `hb` of a V line) is one item for each number, all with its name.
    std::vector<Param> params;
    // Those that are no number, of an R, C, L, E, F, G or H line; `r`, `c` or `l`
    // for the value of an R, C or L line. In `port_elements`, `multiports` and
    // `black_boxes` also a word, as it is written (`nodemap=i1o1`)
    std::vector<Expression> expressions;

    std::string_view name() const { return line->name(); }
    // The node at `place`; kNoId when the line has none there
    NodeId node(std::size_t place) const { return place < nodes.size() ? nodes[place] : kNoId; }
    // The parameter `name` (any letter case), or null; the last one of a name
    // given twice
    const Param* param(std::string_view name) const;
};

// The places of the nodes of a MOSFET (a JFET too) and of a BJT. The nodes of the other
// devices are `n+ n-`, for E and G lines then those that control it, by pairs.
constexpr std::size_t kDrain = 0, kGate = 1, kSource = 2, kBulk = 3;
constexpr std::size_t kCollector = 0, kBase = 1, kEmitter = 2, kSubstrate = 3;

// An R, C or L line
struct PassiveDevice : Device {
    // The resistance, capacitance or inductance of the line. False: it is one
    // of the `expressions`, or the model gives it from the parameters. (`scale`
    // and `tc1` are in `params`: the value is the one before them.)
    bool has_value = false;
    double value = 0;
};

// A V, I or P line
struct SourceDevice : Device {
    // The DC value of the line; without one, that of its function at time 0,
    // which an operating point uses
    bool has_dc = false;
    double dc = 0;
    bool has_ac = false;
    double ac_mag = 0;
    double ac_phase = 0;
    // The function of time: its name (`pulse`, `pwl`, `sin`; empty without
    // one) and its arguments in order, for a `pwl` time and value by turns, for a
    // `pl` value and time. A word is NaN: the `z` of a `pwlz` (not connected), the
    // pattern of a `pat`.
    // Those with a key (`td=1n`) and the repeat flag of a `pwl` (`r=0` for a
    // bare `R`) are in `params`.
    std::string_view function;
    std::vector<double> function_values;
};

struct MosfetDevice : Device {
    // The length and width that choose the model, in meters (after
    // `.option scale`; 0 when they cannot be computed), and the number of fingers
    double l = 0;
    double w = 0;
    double nf = 1;
};

// An E, F, G or H line
struct ControlledSourceDevice : Device {
    using Form = ControlledSource::Form;
    char kind = 'E'; // 'E' and 'G': controlled by voltages. 'F' and 'H': by currents
    Form form = Form::Linear;
    // F, H: the voltage sources that control it, as places in
    // Cell::voltage_sources (kNoId for one that was not found)
    std::vector<std::uint32_t> sources;
    // The numbers of the form, as ControlledSource::Form says, without those that HSPICE does
    // not use. A Poly has two or more.
    std::vector<double> values;
    std::size_t denominator = 0; // as ControlledSource::denominator, for `values`
};

// `linear`, `poly`, `pwl`, `behavioral`, `laplace`, ...
const char* form_name(ControlledSourceDevice::Form form);

// A K line: two inductors and their coupling, or any number of inductors on one core, whose
// card is the `model`
struct MutualInductorDevice : Device {
    // Places in Cell::inductors. Those of the instances in the cell (`K1 X1.L1 X2.L1 0.5`)
    // come after them, counted as Call::first_inductor. kNoInductor: it was not found
    std::vector<FlatInductor> inductors;
    double coupling = 0; // 0 with a core
};

// An X line whose instance cannot be made
struct BlackBox : Device {
    // What its name finds: a subckt with another number of ports, or one that the
    // line is in. Null: nothing
    const SubcktDef* def = nullptr;
};

// ------------------------------------------------------------------ cells

// An X line: an instance of another cell in a cell
struct Call {
    const ElementLine* line = nullptr;
    CellId cell = 0;
    double m = 1;              // of its line
    std::vector<NodeId> nodes; // of the cell that holds the line, one for each port
    // Where the nodes and the inductors of the instance start, counted from
    // those of the instance that holds the line
    FlatNode first_node = 0;
    FlatInductor first_inductor = 0;

    std::string_view name() const { return line->name(); }
};

// A voltage that an `.ic` or a `.nodeset` line gives a node for the operating point
struct StartVoltage {
    const Item<NodeVoltage>* line = nullptr;
    NodeId node = kGround; // of the cell
    double value = 0;
    // `.ic` holds the node at the value; with `.nodeset` the solver only starts there
    bool is_held = false;
};

struct Cell {
    const SubcktDef* def = nullptr; // null: the top level of the netlist
    // None where the elaboration starts: the ports of a subckt are own nodes there
    std::uint32_t ports = 0;
    // The names of its ports when a `.connect` of its body joins nodes: a port then has the name
    // that its net keeps. Else empty, and the names are those of the `.subckt` line.
    std::vector<std::string_view> port_names;
    std::vector<std::string_view> nodes; // the names of its own nodes, as first written
    // The nodes in its instances that its lines name: `V1 Xb.vreg 0 1` is on
    // the node `vreg` of `Xb`. (A port of `Xb` is the node that it joins.)
    // Counted as Call::first_node, in this order.
    std::vector<FlatNode> inner_nodes;
    std::vector<Call> calls; // in line order

    // Its devices by type, each list in line order
    std::vector<PassiveDevice> resistors;
    std::vector<PassiveDevice> capacitors;
    std::vector<PassiveDevice> inductors;
    std::vector<SourceDevice> voltage_sources;
    std::vector<SourceDevice> current_sources;
    std::vector<SourceDevice> port_elements; // P lines
    std::vector<MosfetDevice> mosfets;
    std::vector<Device> bjts;
    std::vector<Device> jfets;
    std::vector<Device> diodes;
    std::vector<ControlledSourceDevice> controlled_sources;
    std::vector<MutualInductorDevice> mutual_inductors;
    std::vector<Device> multiports; // T, U, W, S, B and N lines, and L lines with a matrix
    // X lines whose instance cannot be made, each a problem of the circuit: most
    // often no definition of the subckt is there (a transistor of a PDK that the
    // deck does not hold). `model` has the name of the subckt; with a card, it is
    // the model of a Verilog-A module. Their values are computed at this level.
    std::vector<BlackBox> black_boxes;

    // The voltages of the `.ic` and `.nodeset` lines of its body, then those of the lines of
    // the top level that name its subckt (`subckt=`). A node can have more than one, here and
    // in the instances: Circuit::start_voltages has the one that counts.
    std::vector<StartVoltage> start_voltages;

    Count copies = 0;       // its instances in the flat circuit
    FlatNode all_nodes = 0; // its own nodes and those of all the instances in it
    FlatInductor all_inductors = 0;

    // The call whose instance has the node or the inductor `place`, one that is not its own.
    // Counted as `first`, which is &Call::first_node or &Call::first_inductor.
    const Call& call_with(std::uint64_t place, std::uint64_t Call::*first) const;
};

// Calls `f` with each list of devices of `cell`, a `Cell` or a `const Cell`.
template <class C, class F>
void for_each_list(C& cell, F f) {
    f(cell.resistors), f(cell.capacitors), f(cell.inductors);
    f(cell.voltage_sources), f(cell.current_sources), f(cell.port_elements);
    f(cell.mosfets), f(cell.bjts), f(cell.jfets), f(cell.diodes);
    f(cell.controlled_sources), f(cell.mutual_inductors), f(cell.multiports);
    f(cell.black_boxes);
}

// An instance of a cell in the flat circuit
struct Instance {
    const Cell* cell = nullptr;
    std::string path;      // `X1.X2`; empty where the elaboration starts
    std::size_t depth = 0; // the number of the instances above it
    // The `m` of its X line times the `m` of every instance above
    double m = 1;
    FlatNode first_node = 0; // the first of its own nodes
    FlatInductor first_inductor = 0;
    std::vector<FlatNode> ports; // the node at each port

    // Of a device or a node in it: `X1.X2.M1`
    std::string full_name(std::string_view name) const;
};

// ---------------------------------------------------------------- circuit

// What is wrong with the deck where an instance reads it. One problem stands for all the instances
// that have it. What the lines name and the deck does not have (a parameter, a model, a subckt) is
// one problem for all the lines that name it: a warning when encrypted text can define it.
struct ElabProblem {
    enum class Kind : std::uint8_t {
        ParserError, // the parser found an error in the line: a value can be missing

        // A value of a line or of a model card
        UndefinedParam,
        UndefinedFunction,
        Statistical,      // `agauss(...)` in a line or a card: it belongs in a `.param`
        StatisticalParam, // the same in an expression of a `.param`
        OverrideSelf,     // an X line passes `w='2*w'`, and no level above defines `w`
        BadValue,         // one that cannot be computed, or that HSPICE does not take
        Multiplier,       // an `m` of zero or less

        // The model of a line
        MissingModel,   // no card of the name
        WrongModel,     // a card of a type, or with a number of nodes, that the line cannot use
        NoBin,          // none of the bins of the name holds the size
        BinLimits,      // a bin of the name does not set its limits
        InductorLevel,  // an `l` card whose `level` is not 3
        ValueThenModel, // `R1 a b 1k rmod`
        NodeCount,      // too many words before the model name of an M line

        // What the names of a line stand for
        DuplicateName,  // an earlier line of the level has the name
        FileTwice,      // the same for each line of a file that a level includes twice
        DuplicateModel, // a level and its active `.if` branches define the name twice
        DuplicateSubckt,
        DuplicateData,
        MissingDevice, // the source of an F or H line, the inductor of a K line
        MissingSubckt, // of an X line
        PortCount,     // an X line has not as many nodes as its subckt has ports
        Cycle,         // an X line in an instance of the subckt that it calls
        TooDeep,       // an X line below kMaxHierarchyDepth levels

        // A statement
        Condition, // of an `.if` line: it cannot be computed
        Connect,
        StartVoltage, // `.ic`, `.nodeset`
        Analysis,
        Output, // an output line or a measure

        NotInCircuit, // a `pwlfile=`, or a source function whose value at t=0 is not known
        TooLarge,     // the circuit has more lines than ElabOptions::max_lines
    };
    Kind kind = Kind::BadValue;
    bool is_error = true; // false: a warning
    std::string message;
    std::string value; // the value that it is about (`W`, `tc1`), when it is about one

    // The first line with the problem; null for a statement and for a model card
    const ElementLine* line = nullptr;
    // Where that line, statement or card is written: its name, or its first word
    const SourceFile* file = nullptr;
    Span at = Span::none();
    const SubcktDef* def = nullptr; // that holds it; null: the top level
    // In the first instance with the problem: the line (`Xa.Xb.M1`), or the instance of a
    // statement (`Xa.Xb`; empty for the root)
    std::string path;

    std::size_t lines = 1; // the lines that have it
    // The same in the flat circuit: each line in each of its instances, each model card once. 0:
    // only subckts that the root does not reach have the problem, and HSPICE does not see it.
    Count count = 1;

    // The cells that have it, each with its first line that does (null for a statement). None: the
    // problem of a model card, or of the deck as a whole
    struct InCell {
        CellId cell = 0;
        const ElementLine* line = nullptr;
    };
    std::vector<InCell> cells;
};

// `undefined_param`, `unresolved_model`, ...: the codes of the query `diagnostics`
const char* kind_name(ElabProblem::Kind kind);

struct Circuit {
    // A cell comes after the cells that it calls. The last one is the root, but for
    // ElabOptions::unreached.
    std::vector<Cell> cells;
    CellId root_cell = 0; // the top level of the netlist, or the subckt asked for
    std::vector<ModelCard> models;
    // The names of the ground (kGround) and of the `.global` nets
    std::vector<std::string_view> shared_nodes;
    // The temperature of the circuit, in degrees Celsius (`temper`), and the one
    // that the values are given for (`.option tnom`): `tc1` changes a value by
    // their difference
    double temperature = 25;
    double nominal_temperature = 25;
    // The deck runs each of `analyses` (in netlist order), once at each of `temperatures`, whose
    // first is `temperature`; the circuit at a point of a sweep (ElabOptions::point) has only
    // that one. The analyses of the `.alter` runs are not here, and a circuit of
    // ElabOptions::subckt has none.
    std::vector<double> temperatures;
    std::vector<AnalysisPlan> analyses;
    // What the output lines and the measures of the top level read of the results, in netlist
    // order, for the same run. What HSPICE leaves out is not there: it is one of the problems.
    std::vector<OutputPlan> outputs;
    std::vector<MeasurePlan> measures;

    // In the order that the lines are read
    std::vector<ElabProblem> problems;
    std::size_t errors = 0; // of `problems`, those in the flat circuit
    std::size_t warnings = 0;
    // The reads where HSPICE can use another value (see FarRead)
    std::vector<FarRead> far_reads;

    // ---- the flat circuit

    Count instance_count() const; // with the root
    FlatNode node_count() const;
    Count device_count() const;
    // The devices of one list: `count(&Cell::mosfets)`
    template <class T>
    Count count(std::vector<T> Cell::*list) const {
        Count n = 0;
        for (const Cell& cell : cells) {
            n = add_counts(n, multiply_counts(cell.copies, (cell.*list).size()));
        }
        return n;
    }

    // Calls `f` with the root and with each instance below it: an instance
    // before those in it, in line order.
    void for_each_instance(const std::function<void(const Instance&)>& f) const;
    // The same with the instances of some cells only: `wanted` has a value for
    // each cell. The rest of the circuit is not visited.
    void for_each_instance(const std::vector<bool>& wanted,
                           const std::function<void(const Instance&)>& f) const;
    Instance root() const;
    // The instance that `call` makes in `above`, an instance of its cell
    Instance child(const Instance& above, const Call& call) const;

    FlatNode node(const Instance& instance, NodeId node) const;
    // `X1.X2.n`; `0` for the ground. (The node, the instance or the device of a
    // name, and what is on a node: circuit_index.h.)
    std::string node_name(FlatNode node) const;
    // `X1.X2.L1`: MutualInductorDevice::inductors is counted from Instance::first_inductor
    std::string inductor_name(FlatInductor inductor) const;

    // The nodes with a voltage of an `.ic` or a `.nodeset`, by their numbers, each with the one
    // that HSPICE takes: an `.ic` before a `.nodeset`, then that of the deepest instance, then
    // the last one (decks `ic_*`)
    std::vector<std::pair<FlatNode, const StartVoltage*>> start_voltages() const;
};

struct ElabOptions {
    // Not empty: elaborate one instance of this top-level subckt, with its
    // default parameters.
    std::string_view subckt;
    // The values at one point of a sweep, in place of those of the netlist:
    //     circuit.analyses[0].loops[0].set(2, options.point);
    //     elaborate(netlist, options, at_point);
    // The errors are those of the point: HSPICE stops there (`point_m_zero`). With two loops
    // the outer one comes first: the numbers of the inner one are those of the circuit at
    // the point of the outer one (`point_dc_stop`, `point_inner_param_stop`).
    SweepPoint point;
    // Also the subckts that no instance path from the root reaches, and the top level when the
    // root is a subckt. Their cells come after the root, with no copies, and what is wrong in
    // them is in `problems` with the count 0.
    bool unreached = false;
    // Nets of every level, as if the top level had them on a `.global` line: a CDL export names
    // them in a comment (`*.GLOBAL vdd!`)
    std::vector<std::string_view> globals;
    // False: each instance is a cell of its own, to check the cells against.
    bool share_cells = true;
    // The elaboration stops with an error after reading this many element and X
    // lines more than the netlist has: where no two instances are alike, a few
    // kilobytes of netlist can expand past memory (some 700 bytes for each
    // instance with one MOSFET).
    std::uint64_t max_lines = 20'000'000;
};

// Elaborates `netlist` into `circuit`. False when `options.subckt` names no
// top-level subckt; any other trouble goes to `circuit.problems`, and the rest
// of the circuit is still built.
bool elaborate(const Netlist& netlist, const ElabOptions& options, Circuit& circuit);

} // namespace spice
