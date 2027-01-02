// The Circuit that `elaborate` makes of small netlists. (tests/expected/circuit.txt
// holds the circuits of whole decks.)
#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "spice/circuit_index.h"
#include "spice/design.h"
#include "test_kit.h"
#include "text/number_text.h"

using namespace spice;

namespace {

// A device of the flat circuit; `device` is null when there is none
template <class T>
struct Placed {
    Instance instance;
    const T* device = nullptr;
};

struct Built : Design {
    explicit Built(const std::string& path, const ElabOptions& options = ElabOptions())
        : Design({path}, ParseOptions(), options) {}

    // The device of the path `path` in the lists `list`
    template <class T>
    Placed<T> device(std::vector<T> Cell::*list, const std::string& path) const {
        Placed<T> found;
        circuit.for_each_instance([&](const Instance& x) {
            for (const T& d : x.cell->*list) {
                if (x.full_name(d.name()) == path) found = Placed<T>{x, &d};
            }
        });
        EXPECT_NE(found.device, nullptr) << path;
        return found;
    }
    // The full name of the node at `place` of the device `path`
    template <class T>
    std::string node(std::vector<T> Cell::*list, const std::string& path, std::size_t place) const {
        const Placed<T> at = device(list, path);
        if (at.device == nullptr) return "no device";
        return circuit.node_name(circuit.node(at.instance, at.device->node(place)));
    }
    // The name of the model of the device `path`, and whether it has no card
    template <class T>
    std::string model_name(std::vector<T> Cell::*list, const std::string& path) const {
        const Placed<T> at = device(list, path);
        if (at.device == nullptr) return "no device";
        if (at.device->model == kNoId) return "none";
        const ModelCard& model = circuit.models.at(at.device->model);
        return std::string(model.name) + (model.card == nullptr ? ", no card" : "");
    }
    std::string r_node(const std::string& path, std::size_t place) const {
        return node(&Cell::resistors, path, place);
    }
    // The full names of all the nodes
    std::set<std::string> nodes() const {
        std::set<std::string> names;
        for (FlatNode k = 0; k < circuit.node_count(); ++k) names.insert(circuit.node_name(k));
        EXPECT_EQ(names.size(), circuit.node_count());
        return names;
    }
    const Cell& root() const { return circuit.cells[circuit.root_cell]; }
    bool has_problem(const std::string& path, const std::string& part) const {
        for (const ElabProblem& p : circuit.problems) {
            const std::string text = p.value + (p.value.empty() ? "" : ": ") + p.message;
            if (p.path == path && test_kit::contains(text, part)) return true;
        }
        return false;
    }
};

// The circuit of the netlist `text` (a title line is added)
std::unique_ptr<Built> build(const std::string& text, ElabOptions options = ElabOptions()) {
    TempFolder folder;
    return std::make_unique<Built>(folder.write("deck.sp", "* test\n" + text).string(), options);
}

double value(const Param* param) { return param == nullptr ? NAN : param->value; }

bool close_to(double a, double b) { return std::fabs(a - b) <= 1e-12 * std::fabs(b); }

using Names = std::set<std::string>;

} // namespace

TEST(Elaborate, OneLevel) {
    auto b = build("R1 a b 1k\n"
                   "R2 B gnd 2k\n"
                   "C1 A 0 1p\n"
                   "V1 a GROUND 1.8\n");
    const Circuit& c = b->circuit;
    EXPECT_TRUE(b->has_circuit);
    EXPECT_EQ(c.errors, 0u);
    EXPECT_EQ(c.warnings, 0u);
    EXPECT_EQ(c.instance_count(), 1u);
    EXPECT_EQ(c.device_count(), 4u);
    // a name in any letter case is one node
    EXPECT_EQ(b->nodes(), (Names{"0", "a", "b"}));
    EXPECT_EQ(c.node_name(kGround), "0");
    ASSERT_EQ(c.cells.size(), 1u);
    const Cell& top = b->root();
    EXPECT_EQ(top.def, nullptr);
    ASSERT_EQ(top.resistors.size(), 2u);
    ASSERT_EQ(top.capacitors.size(), 1u);
    ASSERT_EQ(top.voltage_sources.size(), 1u);
    const PassiveDevice& r1 = top.resistors[0];
    const PassiveDevice& r2 = top.resistors[1];
    EXPECT_EQ(r1.nodes, (std::vector<NodeId>{1, 2}));
    EXPECT_EQ(r2.nodes, (std::vector<NodeId>{2, kGround}));
    EXPECT_EQ(top.capacitors[0].nodes, (std::vector<NodeId>{1, kGround}));
    EXPECT_EQ(top.voltage_sources[0].node(1), kGround);
    EXPECT_EQ(r1.name(), "R1");
    EXPECT_TRUE(r1.has_value);
    EXPECT_EQ(r1.value, 1000.0);
    EXPECT_EQ(top.voltage_sources[0].dc, 1.8);
    EXPECT_EQ(c.temperature, 25.0);
}

// The example at the top of spice/circuit.h
TEST(Elaborate, EqualInstancesAreOneCell) {
    auto b = build(".model nch nmos level=54\n"
                   ".subckt inv a y w=1u\n"
                   "M1 y a 0 0 nch w=w l=30n\n"
                   ".ends\n"
                   "X1 a b inv\n"
                   "X2 b c inv\n"
                   "X3 c d inv w=2u\n"
                   "X4 c d inv w='1u' m=2\n");
    const Circuit& c = b->circuit;
    ASSERT_EQ(c.cells.size(), 3u);
    EXPECT_EQ(c.cells[0].def->name(), "inv");
    EXPECT_EQ(c.cells[0].copies, 3u);
    EXPECT_EQ(c.cells[1].copies, 1u);
    ASSERT_EQ(c.cells[0].mosfets.size(), 1u);
    EXPECT_EQ(c.cells[0].mosfets[0].w, 1e-6);
    EXPECT_EQ(c.cells[1].mosfets[0].w, 2e-6);
    const Cell& top = b->root();
    ASSERT_EQ(top.calls.size(), 4u);
    EXPECT_EQ(top.calls[0].cell, 0u);
    EXPECT_EQ(top.calls[1].cell, 0u);
    EXPECT_EQ(top.calls[2].cell, 1u);
    // `m` belongs to the call: the contents are the same
    EXPECT_EQ(top.calls[3].cell, 0u);
    EXPECT_EQ(top.calls[3].m, 2.0);
    EXPECT_EQ(c.instance_count(), 5u);
    EXPECT_EQ(c.count(&Cell::mosfets), 4u);
    EXPECT_EQ(b->node(&Cell::mosfets, "X2.M1", kDrain), "c");
    EXPECT_EQ(b->node(&Cell::mosfets, "X2.M1", kGate), "b");
}

TEST(Elaborate, Hierarchy) {
    auto b = build(".subckt rc in out r=1k\n"
                   "R1 in mid r\n"
                   "C1 mid out 1p\n"
                   ".ends\n"
                   ".subckt pair a b\n"
                   "X1 a n rc\n"
                   "X2 n b rc r='2*rtop' m=3\n"
                   ".ends\n"
                   ".param rtop=5k\n"
                   "Xp1 in out pair\n"
                   "Xp2 out out2 pair m=2\n");
    const Circuit& c = b->circuit;
    EXPECT_EQ(c.errors, 0u);
    // the top level, two `pair` and four `rc`; two of `rc` are different
    EXPECT_EQ(c.instance_count(), 7u);
    EXPECT_EQ(c.cells.size(), 4u);
    std::vector<std::string> paths;
    c.for_each_instance([&](const Instance& x) { paths.push_back(x.path); });
    EXPECT_EQ(paths,
              (std::vector<std::string>{"", "Xp1", "Xp1.X1", "Xp1.X2", "Xp2", "Xp2.X1", "Xp2.X2"}));

    // A port is the node of the X line; a node inside is one for each instance
    EXPECT_EQ(b->r_node("Xp1.X1.R1", 0), "in");
    EXPECT_EQ(b->r_node("Xp1.X1.R1", 1), "Xp1.X1.mid");
    EXPECT_EQ(b->r_node("Xp1.X2.R1", 0), "Xp1.n");
    EXPECT_EQ(b->r_node("Xp1.X2.R1", 1), "Xp1.X2.mid");
    EXPECT_EQ(b->node(&Cell::capacitors, "Xp1.X2.C1", 1), "out");
    EXPECT_EQ(b->nodes(), (Names{"0", "in", "out", "out2", "Xp1.n", "Xp1.X1.mid", "Xp1.X2.mid",
                                 "Xp2.n", "Xp2.X1.mid", "Xp2.X2.mid"}));

    // The values use the parameters of the instance; `m` multiplies down
    const Placed<PassiveDevice> r1 = b->device(&Cell::resistors, "Xp1.X1.R1");
    const Placed<PassiveDevice> r2 = b->device(&Cell::resistors, "Xp1.X2.R1");
    const Placed<PassiveDevice> deep = b->device(&Cell::resistors, "Xp2.X2.R1");
    EXPECT_EQ(r1.device->value, 1000.0);
    EXPECT_EQ(r2.device->value, 10000.0);
    EXPECT_EQ(r1.instance.m, 1.0);
    EXPECT_EQ(r2.instance.m, 3.0);
    EXPECT_EQ(deep.instance.m, 6.0);
    EXPECT_EQ(deep.device->m, 1.0);
}

// The number of a node in the flat circuit, and back
TEST(Elaborate, FlatNodes) {
    auto b = build(".global vdd\n"
                   ".subckt leaf a\n"
                   "R1 a n1 1\nR2 n1 n2 1\nR3 n2 vdd 1\n"
                   ".ends\n"
                   ".subckt none a\n"
                   "R1 a 0 1\n"
                   ".ends\n"
                   ".subckt mid a\n"
                   "X0 a none\nX1 a leaf\nX2 b none\nX3 b leaf\nX4 a none\n"
                   ".ends\n"
                   "X1 p none\nX2 p mid\nX3 q mid\n");
    const Circuit& c = b->circuit;
    EXPECT_EQ(b->nodes(),
              (Names{"0", "vdd", "p", "q", "X2.b", "X2.X1.n1", "X2.X1.n2", "X2.X3.n1", "X2.X3.n2",
                     "X3.b", "X3.X1.n1", "X3.X1.n2", "X3.X3.n1", "X3.X3.n2"}));
    // the own nodes of an instance have numbers one after the other
    FlatNode next = c.shared_nodes.size();
    c.for_each_instance([&](const Instance& x) {
        EXPECT_EQ(x.first_node, next) << x.path;
        next += x.cell->nodes.size();
    });
    EXPECT_EQ(next, c.node_count());
    EXPECT_EQ(b->r_node("X3.X3.R1", 0), "X3.b");
    EXPECT_EQ(b->r_node("X3.X3.R3", 1), "vdd");
}

// HSPICE has one node for each full name: a line that names `Xb.vreg` is on the
// node `vreg` of the instance `Xb` (deck `node_dotted_collision`).
TEST(Elaborate, ANodeInAnInstance) {
    auto b = build(".global vdd\n"
                   ".subckt leaf a\nR1 a n 1\nR2 n vdd 1\n.ends\n"
                   ".subckt block a y\n"
                   "R1 a vreg 1\nC1 X1.N 0 1p\nX1 vreg leaf\nR2 vreg y 1\n"
                   ".ends\n"
                   "V1 xb.VREG 0 1.2\n"
                   "Xb a y block\nXc a y block\n"
                   "R1 Xb.X1.n Xc.X1.n 1\n"
                   "R2 Xc.zz Xd.n 1\n" // no such node; no such instance
                   "Xe Xb.vreg leaf\n");
    const Circuit& c = b->circuit;
    // each node once, and none without a line
    EXPECT_EQ(b->nodes(), (Names{"0", "vdd", "a", "y", "Xc.zz", "Xd.n", "Xb.vreg", "Xb.X1.n",
                                 "Xc.vreg", "Xc.X1.n", "Xe.n"}));
    EXPECT_EQ(b->node(&Cell::voltage_sources, "V1", 0), "Xb.vreg");
    EXPECT_EQ(b->r_node("Xb.R1", 1), "Xb.vreg");
    EXPECT_EQ(b->node(&Cell::capacitors, "Xb.C1", 0), "Xb.X1.n");
    EXPECT_EQ(b->node(&Cell::capacitors, "Xc.C1", 0), "Xc.X1.n");
    EXPECT_EQ(b->r_node("R1", 0), "Xb.X1.n");
    EXPECT_EQ(b->r_node("R1", 1), "Xc.X1.n");
    EXPECT_EQ(b->r_node("R2", 0), "Xc.zz");
    EXPECT_EQ(b->r_node("R2", 1), "Xd.n");
    EXPECT_EQ(b->r_node("Xe.R1", 0), "Xb.vreg");
    EXPECT_EQ(c.errors + c.warnings, 0u);
    EXPECT_EQ(c.cells.size(), 3u);

    // the name of an instance or of a node can hold a `.`
    b = build(".subckt s a\nR1 a n.1 1\nR2 n.1 0 1\n.ends\nX.1 p s\nV1 X.1.n.1 0 1\n");
    EXPECT_EQ(b->nodes(), (Names{"0", "p", "X.1.n.1"}));
    EXPECT_EQ(b->node(&Cell::voltage_sources, "V1", 0), "X.1.n.1");
}

// A port that a line names by the path of its instance is the node that the port joins, and a
// `.global` name written so is a node of its own (decks `port_from_outside`,
// `global_from_outside`).
TEST(Elaborate, APortByItsPath) {
    auto b = build(".global vdd\n"
                   ".subckt leaf p q\nR1 p q 1\nR2 q vdd 1\n.ends\n"
                   ".subckt block a b\nX1 a n leaf\nX2 0 b leaf\nR1 X1.q X2.Q 1\n.ends\n"
                   "Xb a y block\n"
                   "R1 xb.A Xb.X1.p 1\n"
                   "R2 Xb.X1.q Xb.n 1\n"
                   "R3 Xb.X2.p Xb.X2.q 1\n"
                   "R4 Xb.vdd vdd 1\n");
    EXPECT_EQ(b->nodes(), (Names{"0", "vdd", "a", "y", "Xb.vdd", "Xb.n"}));
    const auto both = [&](const char* r) { return b->r_node(r, 0) + " " + b->r_node(r, 1); };
    EXPECT_EQ(both("Xb.R1"), "Xb.n y");
    EXPECT_EQ(both("R1"), "a a");
    EXPECT_EQ(both("R2"), "Xb.n Xb.n");
    EXPECT_EQ(both("R3"), "0 y");
    EXPECT_EQ(both("R4"), "Xb.vdd vdd");
    // (two names of a node in an instance are one node of the cell)
    EXPECT_EQ(b->root().inner_nodes.size(), 1u);
    EXPECT_EQ(b->circuit.errors + b->circuit.warnings, 0u);

    // A port `gnd` is found as `0` only (`port_gnd_from_outside`), and `0` with no such port is
    // a name as any other (`ground_from_outside`).
    b = build(".subckt s p gnd\nR1 p gnd 1\n.ends\nX1 a m s\nR2 X1.gnd X1.0 1\n"
              ".subckt t p\nR1 p 0 1\n.ends\nX2 a t\nR3 X2.0 0 1\n");
    EXPECT_EQ(b->nodes(), (Names{"0", "a", "m", "X1.gnd", "X2.0"}));
    EXPECT_EQ(b->r_node("R2", 1), "m");

    // A node has the name that a `.connect` of the body keeps, a port too, and the other name is
    // a node of its own (`path_connect_port`, `path_connect_body`). A `\` is no part of the path
    // (`path_escape_dot`).
    b = build(".subckt s p\nR1 n 0 1\nR2 p j 1\nR3 k 0 1\n.connect n p\n.connect j k\n.ends\n"
              "X1 a s\nR1 X1.n X1.p 1\nR2 X1\\.j X1.k 1\n");
    EXPECT_EQ(both("R1"), "a X1.p");
    EXPECT_EQ(both("R2"), "X1.j X1.k");
    EXPECT_EQ(both("X1.R2"), "a X1.j");

    // The port of a port, in any order of the lines
    b = build(".subckt s p q\nR1 p q 1\n.ends\n"
              "R1 X3.p 0 1\nX3 X2.q 0 s\nX2 X1.q X1.p s\nX1 a b s\n");
    EXPECT_EQ(b->nodes(), (Names{"0", "b", "a"}));
    EXPECT_EQ(b->r_node("R1", 0), "a");
    EXPECT_EQ(b->r_node("X3.R1", 0), "a");
    EXPECT_EQ(b->r_node("X2.R1", 0), "b");

    // Each is the port of the other: one node
    b = build(".subckt s p\nR1 p 0 1\n.ends\nX1 X2.p s\nX2 X1.p s\nR1 X1.p X2.p 1\n");
    EXPECT_EQ(b->nodes(), (Names{"0", "X2.p"}));
    EXPECT_EQ(b->r_node("X1.R1", 0), "X2.p");
    EXPECT_EQ(b->r_node("X2.R1", 0), "X2.p");
    EXPECT_EQ(b->r_node("R1", 0) + b->r_node("R1", 1), "X2.pX2.p");
}

TEST(Elaborate, GlobalNodes) {
    auto b = build(".global vdd\n"
                   ".subckt cell a\n"
                   "R1 a vdd 1\n"
                   "R2 a inside 1\n"
                   ".ends\n"
                   ".subckt own_vdd a vdd\n"
                   "R1 a vdd 1\n"
                   ".ends\n"
                   ".subckt gnd_port a gnd\n"
                   "R1 a gnd 1\n"
                   ".ends\n"
                   "X1 n1 cell\n"
                   "X2 n1 other own_vdd\n"
                   "X3 n1 n2 gnd_port\n"
                   "V1 VDD 0 1\n");
    // a global node is the same node inside a subckt
    EXPECT_EQ(b->r_node("X1.R1", 1), "vdd");
    EXPECT_EQ(b->node(&Cell::voltage_sources, "V1", 0), "vdd");
    EXPECT_EQ(b->r_node("X1.R2", 1), "X1.inside");
    // a port of the name of a global node is the port
    EXPECT_EQ(b->r_node("X2.R1", 1), "other");
    // a port of a name of the ground is the port too (`nr_port_gnd`)
    EXPECT_EQ(b->r_node("X3.R1", 1), "n2");
    EXPECT_EQ(b->circuit.warnings, 0u);
    EXPECT_EQ(b->circuit.errors, 0u);
}

// Of a key that a card sets twice HSPICE uses the last (deck `card_dup_key`), but
// the first of a limit of a bin (deck `bin_limit_twice`).
TEST(Elaborate, AKeyThatACardSetsTwice) {
    auto b = build(".model n nmos vth0=0.24 lmin=1u vth0=0.32 lmin=2u\nM1 a b 0 0 n l=1u w=1u\n");
    ASSERT_EQ(b->circuit.models.size(), 1u);
    EXPECT_EQ(value(b->circuit.models[0].param("VTH0")), 0.32);
    EXPECT_EQ(value(b->circuit.models[0].param("lmin")), 1e-6);
}

TEST(Elaborate, MosfetsAndCards) {
    auto b = build(".model nch.1 nmos lmin=0.1u lmax=1u wmin=0.1u wmax=10u vth0=0.4\n"
                   ".model nch.2 nmos lmin=1u lmax=10u wmin=0.1u wmax=10u vth0=0.5\n"
                   ".subckt mac d g s b w=1u dvt=0\n"
                   ".model loc nmos vth0='0.4+dvt'\n"
                   "M1 d g s b loc l=0.2u w=w\n"
                   ".ends\n"
                   "M1 d g 0 0 nch l=0.5u w=1u nf=2 m=4\n"
                   "M2 d g 0 0 nch 2u 1u 3p 4p\n"
                   "M3 d g 0 nch l=0.5u w=1u\n"
                   "Xa d g 0 0 mac\n"
                   "Xb d g 0 0 mac w=2u\n"
                   "Xc d g 0 0 mac dvt=0.1\n");
    const Circuit& c = b->circuit;
    EXPECT_EQ(c.errors, 0u);
    ASSERT_EQ(b->root().mosfets.size(), 3u);
    const MosfetDevice& m1 = b->root().mosfets[0];
    ASSERT_EQ(m1.nodes.size(), 4u);
    EXPECT_EQ(b->node(&Cell::mosfets, "M1", kDrain), "d");
    EXPECT_EQ(b->node(&Cell::mosfets, "M1", kGate), "g");
    EXPECT_EQ(m1.nodes[kSource], kGround);
    EXPECT_EQ(m1.nodes[kBulk], kGround);
    EXPECT_TRUE(close_to(m1.l, 0.5e-6));
    EXPECT_TRUE(close_to(m1.w, 1e-6));
    EXPECT_EQ(m1.nf, 2.0);
    EXPECT_EQ(m1.m, 4.0);
    ASSERT_NE(m1.model, kNoId);
    EXPECT_EQ(c.models[m1.model].name, "nch.1");
    EXPECT_EQ(c.models[m1.model].type(), ModelType::Nmos);
    EXPECT_TRUE(close_to(value(m1.param("NF")), 2.0));
    EXPECT_EQ(value(c.models[m1.model].param("VTH0")), 0.4);

    // the values by place: L and W, then AD and AS
    const MosfetDevice& m2 = b->root().mosfets[1];
    EXPECT_TRUE(close_to(m2.l, 2e-6));
    EXPECT_EQ(c.models[m2.model].name, "nch.2");
    EXPECT_TRUE(close_to(value(m2.param("ad")), 3e-12));
    EXPECT_TRUE(close_to(value(m2.param("as")), 4e-12));
    EXPECT_EQ(m2.param("w"), nullptr);
    // three nodes: no bulk
    const MosfetDevice& m3 = b->root().mosfets[2];
    EXPECT_EQ(m3.nodes.size(), 3u);
    EXPECT_EQ(m3.node(kBulk), kNoId);
    EXPECT_EQ(m3.model, m1.model);

    // The card of a subckt: Xa and Xb have the same values (the card does
    // not read `w`), Xc has others
    const ModelId a = b->device(&Cell::mosfets, "Xa.M1").device->model;
    const ModelId b_card = b->device(&Cell::mosfets, "Xb.M1").device->model;
    const ModelId c_card = b->device(&Cell::mosfets, "Xc.M1").device->model;
    ASSERT_NE(a, kNoId);
    EXPECT_EQ(a, b_card);
    ASSERT_NE(a, c_card);
    EXPECT_EQ(c.models[a].card, c.models[c_card].card);
    EXPECT_EQ(value(c.models[c_card].param("vth0")), 0.5);
    // nch.1, nch.2, and two of `loc`
    EXPECT_EQ(c.models.size(), 4u);
}

// A card of a level above reads the parameters of its own instance: the
// instances of `leaf` differ though nothing is passed to them.
TEST(Elaborate, ACardOfTheLevelAbove) {
    auto b = build(".subckt leaf d g\nM1 d g 0 0 loc l=1u w=1u\n.ends\n"
                   ".subckt mid d g dvt=0\n.model loc nmos vth0='0.4+dvt'\nX1 d g leaf\n.ends\n"
                   "X1 a b mid\nX2 a b mid dvt=0.1\nX3 a b mid dvt='0.05*2'\n");
    const Circuit& c = b->circuit;
    EXPECT_EQ(c.cells.size(), 5u);
    auto vth0 = [&](const std::string& path) {
        return value(c.models[b->device(&Cell::mosfets, path).device->model].param("vth0"));
    };
    EXPECT_EQ(vth0("X1.X1.M1"), 0.4);
    EXPECT_EQ(vth0("X2.X1.M1"), 0.5);
    EXPECT_EQ(vth0("X3.X1.M1"), 0.5);
    EXPECT_EQ(c.models.size(), 2u);
}

TEST(Elaborate, SourcesBoundByName) {
    auto b = build(".subckt sense a b\n"
                   "F1 a 0 Vs 2\n"
                   "V0 a 0 0\n"
                   "Vs b 0 0\n"
                   "L1 a 0 1n\n"
                   "K1 L1 l2 0.5\n"
                   "L2 b 0 1n\n"
                   ".ends\n"
                   "Vs x 0 1\n"
                   "X1 p q sense\n"
                   "E1 out 0 p q 10\n"
                   "H1 out2 0 nosuch 1\n");
    const Circuit& c = b->circuit;
    ASSERT_EQ(c.cells.size(), 2u);
    const Cell& sense = c.cells[0];
    ASSERT_EQ(sense.controlled_sources.size(), 1u);
    ASSERT_EQ(sense.mutual_inductors.size(), 1u);
    // The F line names the `Vs` of its own level, which comes after it
    const ControlledSourceDevice& f = sense.controlled_sources[0];
    EXPECT_EQ(f.kind, 'F');
    EXPECT_EQ(f.form, ControlledSourceDevice::Form::Linear);
    EXPECT_EQ(f.sources, (std::vector<std::uint32_t>{1}));
    EXPECT_EQ(sense.voltage_sources[1].name(), "Vs");
    EXPECT_EQ(f.values, (std::vector<double>{2.0}));
    EXPECT_EQ(sense.mutual_inductors[0].inductors, (std::vector<FlatInductor>{0, 1}));
    EXPECT_EQ(sense.mutual_inductors[0].coupling, 0.5);
    // E: the two nodes that control it
    ASSERT_EQ(b->root().controlled_sources.size(), 2u);
    EXPECT_EQ(b->node(&Cell::controlled_sources, "E1", 0), "out");
    EXPECT_EQ(b->node(&Cell::controlled_sources, "E1", 2), "p");
    EXPECT_EQ(b->node(&Cell::controlled_sources, "E1", 3), "q");
    // a source that is not there
    EXPECT_EQ(b->root().controlled_sources[1].sources, (std::vector<std::uint32_t>{kNoId}));
    EXPECT_EQ(c.errors, 1u);
    EXPECT_TRUE(b->has_problem("H1", "no voltage source"));
}

// A `\` before a character that is no letter and no digit is not a part of the name of a node or
// an element (decks `name_backslash*`, `name_escape*` of tests/hspice).
TEST(Elaborate, ABackslashInAName) {
    auto b = build(".global g\\[1\\]\n"
                   ".subckt s p\\[0\\]\nR1 P[0] n\\[1\\] 1\nR2 n[1] g[1] 1\n.ic v(n[1])=1\n.ends\n"
                   "X\\[1\\] a\\[1\\] s\nR1 A[1] X[1].n\\[1\\] 1\nV1 b 0 1\n"
                   "F1 b 0 V\\#2 1\nV#2 g[1] 0 1\nR3 n\\b nb 1\n");
    EXPECT_EQ(b->nodes(),
              (Names{"0", "g\\[1\\]", "a\\[1\\]", "b", "n\\b", "nb", "X\\[1\\].n\\[1\\]"}));
    EXPECT_EQ(b->r_node("R1", 1), "X\\[1\\].n\\[1\\]");
    EXPECT_EQ(b->circuit.errors + b->circuit.warnings, 0u);
    EXPECT_EQ(b->circuit.start_voltages().size(), 1u);

    // Two lines with one name; and a subckt, whose name keeps the `\`
    b = build("R\\[2\\] a 0 1\nR[2] a 0 2\n");
    EXPECT_TRUE(b->has_problem("R[2]", "line 2 has this name already"));
    b = build(".subckt s\\[1\\] p\nR1 p 0 1\n.ends\nX1 a s\\[1\\]\nX2 a s[1]\n");
    EXPECT_EQ(b->circuit.instance_count(), 2u);
    EXPECT_TRUE(b->has_problem("X2", "no visible definition of subckt `s[1]`"));
}

// A K line names an inductor of an instance by its path (decks `k_path*` of
// tests/hspice). The inductors of an instance have places after those of the cell.
TEST(Elaborate, AnInductorInAnInstance) {
    auto b = build(".subckt leaf a\nL1 a n 1n\nL2 n 0 2n\n.ends\n"
                   ".subckt block a\nX1 a leaf\nK1 x1.l2 L9 0.5\nR1 a 0 1\nX2 a leaf\n"
                   "L9 a 0 9n\nK2 X2.L1 X1.L1 0.4\n.ends\n"
                   "K1 Xb.X2.L2 Xc.L9 0.1\nXr a 0 res\nXb a block\nXc a block\nL1 a 0 1n\n"
                   "K2 L1 Xb.L9 0.2\nK3 Xb.L7 Xz.L1 0.3\n.subckt res a b\nR1 a b 1\n.ends\n");
    const Circuit& c = b->circuit;
    // The k-th inductor of the walk has the number k.
    std::vector<std::string> inductors;
    c.for_each_instance([&](const Instance& x) {
        EXPECT_EQ(x.first_inductor, inductors.size()) << x.path;
        for (const PassiveDevice& l : x.cell->inductors) inductors.push_back(x.full_name(l.name()));
    });
    ASSERT_EQ(inductors.size(), 11u);
    EXPECT_EQ(c.count(&Cell::inductors), 11u);
    for (std::size_t k = 0; k < inductors.size(); ++k) EXPECT_EQ(c.inductor_name(k), inductors[k]);

    std::vector<std::string> coupled;
    c.for_each_instance([&](const Instance& x) {
        for (const MutualInductorDevice& k : x.cell->mutual_inductors) {
            std::string text = x.full_name(k.name());
            for (FlatInductor l : k.inductors) {
                text += l == kNoInductor ? " -" : " " + c.inductor_name(x.first_inductor + l);
            }
            coupled.push_back(text);
        }
    });
    EXPECT_EQ(coupled,
              (std::vector<std::string>{"K1 Xb.X2.L2 Xc.L9", "K2 L1 Xb.L9", "K3 - -",
                                        "Xb.K1 Xb.X1.L2 Xb.L9", "Xb.K2 Xb.X2.L1 Xb.X1.L1",
                                        "Xc.K1 Xc.X1.L2 Xc.L9", "Xc.K2 Xc.X2.L1 Xc.X1.L1"}));
    EXPECT_EQ(c.cells.size(), 4u);
    EXPECT_EQ(c.errors, 2u);
    EXPECT_TRUE(b->has_problem("K3", "no inductor `Xb.L7`"));
    EXPECT_TRUE(b->has_problem("K3", "no inductor `Xz.L1`"));
}

// Decks `k_core*`, `k_ideal*`, `l_poly*`, `c_infinity`, `l_reluctance_keys`
TEST(Elaborate, CoresPolynomialsAndMatrices) {
    auto b = build(".param k=2 mc=0.5 ideal=0.1\n.model mc core ms=1e6\n"
                   "L1 a 0 nt=10\nL2 b 0 nt=20\nL3 c 0 1n\n"
                   "K1 L1 L2 mc\nK2 L1 L2 L3 mc\nK3 L1 L2 k=mc\nK4 L1 L2 ideal\n"
                   "L4 a b poly 1n '1n*k' l=9n\nC1 a b infinity\n"
                   "L5 a 0 b 0 reluctance=(1,1,'k*1e9' 2 2 1e9) shortall=no\n");
    EXPECT_EQ(b->circuit.errors, 0u);
    const std::vector<MutualInductorDevice>& mutual = b->root().mutual_inductors;
    ASSERT_EQ(mutual.size(), 4u);
    EXPECT_NE(mutual[0].model, kNoId);
    EXPECT_EQ(mutual[1].inductors, (std::vector<FlatInductor>{0, 1, 2}));
    EXPECT_NE(mutual[1].model, kNoId);
    EXPECT_EQ(mutual[2].model, kNoId);
    EXPECT_EQ(mutual[2].coupling, 0.5);
    EXPECT_EQ(mutual[3].coupling, 1);
    const PassiveDevice& poly = b->root().inductors[3];
    EXPECT_EQ(poly.value, 1e-9);
    ASSERT_EQ(poly.params.size(), 2u);
    EXPECT_EQ(poly.params[1].value, 2e-9);
    EXPECT_TRUE(std::isinf(b->root().capacitors[0].value));
    ASSERT_EQ(b->root().multiports.size(), 1u);
    EXPECT_EQ(b->root().multiports[0].params.size(), 6u);
    EXPECT_EQ(b->root().multiports[0].params[2].value, 2e9);
    EXPECT_TRUE(build("L1 a 0 1n\nK1 L1 none\n")->has_problem("K1", "no CORE card `none`"));
}

// It is in the instance with the longest name on its path, or nowhere: `X1.L.1` is the inductor
// `L.1` of `X1`, but not with an instance `X1.L` (decks `k_path_element_dot*`).
TEST(Elaborate, AnInductorThatHoldsADot) {
    const std::string text = ".subckt s a\nL.1 a 0 1n\n.ends\n.subckt t a\nL9 a 0 9n\n.ends\n"
                             "X1 a s\nL2 a 0 1n\nK1 x1.l.1 L2 0.5\n";
    auto b = build(text);
    EXPECT_EQ(b->circuit.errors, 0u);
    EXPECT_EQ(b->circuit.inductor_name(b->root().mutual_inductors[0].inductors[0]), "X1.L.1");
    b = build(text + "X1.L a t\n");
    EXPECT_TRUE(b->has_problem("K1", "no inductor `x1.l.1`"));
    b = build(text + "X1.L a s\nK2 x1.l.l.1 L2 0.5\n");
    EXPECT_TRUE(b->has_problem("K1", "no inductor `x1.l.1`"));
    EXPECT_EQ(b->circuit.inductor_name(b->root().mutual_inductors[1].inductors[0]), "X1.L.L.1");
}

TEST(Elaborate, StartAtASubckt) {
    const char* text = ".param r0=1k\n"
                       ".subckt div top bot k=2\n"
                       "R1 top mid 'r0*k'\n"
                       "R2 mid bot r0\n"
                       ".ends\n"
                       "X1 a b div\n"
                       "R9 a b 1\n";
    ElabOptions options;
    options.subckt = "DIV";
    auto b = build(text, options);
    const Circuit& c = b->circuit;
    EXPECT_TRUE(b->has_circuit);
    EXPECT_EQ(c.errors, 0u);
    // only the lines of the subckt, with its default parameters; its
    // ports are nodes
    ASSERT_EQ(c.cells.size(), 1u);
    EXPECT_EQ(b->root().def->name(), "div");
    EXPECT_EQ(b->nodes(), (Names{"0", "top", "bot", "mid"}));
    ASSERT_EQ(b->root().resistors.size(), 2u);
    EXPECT_EQ(b->root().resistors[0].value, 2000.0);

    options.subckt = "nosuch";
    EXPECT_FALSE(build(text, options)->has_circuit);
}

// Each line is in the circuit, also one with a problem.
TEST(Elaborate, ProblemsLeaveTheRest) {
    auto b = build(".subckt leaf a b\n"
                   "R1 a b 1\n"
                   ".ends\n"
                   "X1 a b nosuch\n"
                   "X2 a leaf\n"
                   "X3 a b leaf\n"
                   "R1 a b 'undefined_name'\n"
                   "D1 a b nomodel\n");
    const Circuit& c = b->circuit;
    EXPECT_EQ(c.errors, 4u);
    EXPECT_TRUE(b->has_problem("X1", "no visible definition of subckt"));
    EXPECT_TRUE(b->has_problem("X2", "it has 1 node, but subckt `leaf` has 2 ports"));
    EXPECT_TRUE(b->has_problem("R1", "undefined parameter"));
    EXPECT_TRUE(b->has_problem("D1", "no D card"));
    // the instance that can be followed, and the devices with a problem
    EXPECT_EQ(c.instance_count(), 2u);
    EXPECT_EQ(c.count(&Cell::resistors), 2u);
    EXPECT_FALSE(b->device(&Cell::resistors, "R1").device->has_value);
    EXPECT_EQ(b->model_name(&Cell::diodes, "D1"), "nomodel, no card");
    EXPECT_EQ(b->model_name(&Cell::black_boxes, "X1"), "nosuch, no card");
    EXPECT_EQ(b->model_name(&Cell::black_boxes, "X2"), "leaf, no card");
    EXPECT_EQ(b->node(&Cell::black_boxes, "X2", 0), "a");
}

// A word with no quotes that starts with a number is that number whatever comes after it. An
// operator `* / + -` in it makes it an expression, where a number takes only the letters, digits
// and `_` after it (decks `r_*` and `param_*` of tests/hspice).
TEST(Elaborate, AWordThatStartsWithANumber) {
    const struct {
        std::string word;
        double value;
    } rows[] = {{"4k7", 4e3},    {"2^3", 2},    {"1.2.3", 1.2},    {"2k#1", 2e3},  {"2k:1", 2e3},
                {"2k;", 2e3},    {"1_000", 1},  {"1k;0.004", 1e3}, {"4k7*2", 8e3}, {"4k7-1k", 3e3},
                {"1k+4k7", 5e3}, {"2^3*2", 16}, {"1+2^3", 9},      {"2**3", 8},    {"'4k7'", 4e3},
                {"'1_000'", 1},  {"1e3.5", 1e3}};
    for (const auto& row : rows) {
        SCOPED_TRACE(row.word);
        auto b = build(".param p=" + row.word +
                       " q=2\n"
                       "R1 a b p m=q\nR2 a b " +
                       row.word + " m=q\nR3 a b m=q r=" + row.word +
                       "\n"
                       "V1 a b dc " +
                       row.word +
                       " ac 1\n"
                       ".subckt cell a b k=1 l=1\nR1 a b k m=l\n.ends\n"
                       "X1 a b cell k=" +
                       row.word + " l=q\n");
        EXPECT_EQ(b->circuit.errors, 0u);
        for (const char* name : {"R1", "R2", "R3", "X1.R1"}) {
            const PassiveDevice& r = *b->device(&Cell::resistors, name).device;
            EXPECT_EQ(r.value, row.value) << name;
            EXPECT_EQ(r.m, 2) << name;
        }
        EXPECT_EQ(b->device(&Cell::voltage_sources, "V1").device->dc, row.value);
    }
}

// The parser reads the nodes of a line with an error, so the device is in the
// circuit, with the values before the error, and one error of the line.
TEST(Elaborate, ALineWithAnError) {
    auto b = build(".subckt cell a b k=1k\n"
                   "R1 a b k\n"
                   ".ends\n"
                   ".model rmod r\n"
                   "R1 a b rmod 1k m=2 3\n" // a word after a key (`r_word_key_word`)
                   "V1 a 0 dc 1 foo\n"
                   "D1 a k sub dio area=2\n"
                   "X1 a b cell k = 2 > 1 ? 7k : 8k\n"
                   "X2 a b nch_lvt w=1u > 2\n");
    const Circuit& c = b->circuit;
    EXPECT_EQ(b->node(&Cell::resistors, "R1", 0), "a");
    EXPECT_EQ(b->node(&Cell::resistors, "R1", 1), "b");
    EXPECT_EQ(b->device(&Cell::resistors, "R1").device->value, 1000);
    EXPECT_EQ(b->model_name(&Cell::resistors, "R1"), "rmod");
    EXPECT_EQ(b->node(&Cell::voltage_sources, "V1", 0), "a");
    EXPECT_EQ(b->node(&Cell::diodes, "D1", 2), "sub");
    // The value just before the text that does not read can be a part of a
    // longer one: it is not used, and neither is the default
    EXPECT_FALSE(b->device(&Cell::resistors, "X1.R1").device->has_value);
    EXPECT_EQ(b->node(&Cell::black_boxes, "X2", 0), "a");
    for (const char* line : {"R1", "V1", "D1", "X1", "X2"}) {
        EXPECT_TRUE(b->has_problem(line, "the parser found an error in the line")) << line;
    }
    EXPECT_TRUE(b->has_problem("X1.R1", "text after it"));
    // and the value of X1.R1: a line with an error has no other problem
    EXPECT_EQ(c.errors, 6u);
}

// An X line whose subckt has no definition is a device with its nodes and its
// parameters: the circuit of a deck without its PDK has each transistor.
TEST(Elaborate, ASubcktWithoutADefinition) {
    auto b = build(".param wn=2u\n"
                   ".subckt inv a y vdd\n"
                   "X1 y a vdd vdd pch_lvt w='wn*2' l=30n m=2 corner=typ\n"
                   "X2 y a 0 0 nch_lvt w=wn l=30n\n"
                   ".ends\n"
                   "X1 a b vdd inv\n"
                   "X2 b c vdd inv m=3\n"
                   "X9 c 0 NCH_LVT\n");
    const Circuit& c = b->circuit;
    // One error for each subckt, however many lines call it
    EXPECT_EQ(c.errors, 2u);
    EXPECT_EQ(c.warnings, 0u);
    EXPECT_TRUE(b->has_problem("X1.X1", "no visible definition of subckt `pch_lvt`"));
    EXPECT_TRUE(b->has_problem("X1.X2", "no visible definition of subckt `nch_lvt`"));
    EXPECT_EQ(c.instance_count(), 3u);
    EXPECT_EQ(c.count(&Cell::black_boxes), 5u);
    EXPECT_EQ(c.device_count(), 5u);
    EXPECT_EQ(b->nodes(), (Names{"0", "a", "b", "c", "vdd"}));

    const Placed<BlackBox> p = b->device(&Cell::black_boxes, "X2.X1");
    ASSERT_NE(p.device, nullptr);
    ASSERT_EQ(p.device->nodes.size(), 4u);
    EXPECT_EQ(b->node(&Cell::black_boxes, "X2.X1", 0), "c");
    EXPECT_EQ(b->node(&Cell::black_boxes, "X2.X1", 1), "b");
    EXPECT_EQ(b->node(&Cell::black_boxes, "X2.X1", 3), "vdd");
    EXPECT_EQ(p.instance.m, 3.0);
    EXPECT_EQ(p.device->m, 2.0);
    EXPECT_TRUE(close_to(value(p.device->param("W")), 4e-6));
    EXPECT_TRUE(close_to(value(p.device->param("l")), 30e-9));
    // A value that is no number stays as it is written
    ASSERT_EQ(p.device->expressions.size(), 1u);
    EXPECT_EQ(p.device->expressions[0].name, "corner");
    EXPECT_EQ(p.device->expressions[0].text, "typ");
    // One name in any letter case is one subckt
    EXPECT_EQ(b->model_name(&Cell::black_boxes, "X9"), "nch_lvt, no card");
    EXPECT_EQ(b->device(&Cell::black_boxes, "X9").device->model,
              b->device(&Cell::black_boxes, "X1.X2").device->model);
}

// A level and its active `.if` branches are one list of definitions (decks `model_if_twice`,
// `model_two_ifs`, `subckt_if_twice`). A branch that is not read defines nothing.
TEST(Elab, ADefinitionInAnIfBlock) {
    const std::string card = ".model rm r rsh=1\n", def = ".subckt s p\nr1 p 0 1\n.ends\n";
    const std::string line = "r9 a 0 rm l=1 w=1\nx1 a s\n";
    const auto in_if = [](const char* condition, const std::string& text) {
        return ".if (" + std::string(condition) + ")\n" + text + ".endif\n";
    };
    EXPECT_TRUE(build(line + card + in_if("1", def))->circuit.problems.empty());
    EXPECT_TRUE(build(line + card + def + in_if("0", card + def))->circuit.problems.empty());
    for (const std::string& text :
         {card + in_if("1", card), in_if("1", card) + card, in_if("1", card) + in_if("1", card)}) {
        const auto b = build(line + def + text);
        ASSERT_EQ(b->circuit.problems.size(), 1u) << text;
        EXPECT_EQ(b->circuit.problems[0].kind, ElabProblem::Kind::DuplicateModel);
    }
    const auto b = build(line + card + def + in_if("1", def));
    ASSERT_EQ(b->circuit.problems.size(), 1u);
    EXPECT_EQ(b->circuit.problems[0].kind, ElabProblem::Kind::DuplicateSubckt);
}

// What else can define the callee of an X line, so that HSPICE runs the deck: a
// `.model` card of a type that HSPICE does not have and an `.hdl` line
// (Verilog-A), an encrypted block (`.prot freelib`). A card of a type that
// HSPICE has does not (deck `hier_model_callee`).
TEST(Elaborate, ACalleeThatIsNoSubckt) {
    auto b = build(".param g=2\n.model amp gainstage gain='g*5'\nX1 a b amp r=1k\nX2 b c amp\n");
    EXPECT_EQ(b->circuit.errors, 0u);
    EXPECT_EQ(b->circuit.warnings, 1u);
    EXPECT_TRUE(b->has_problem("X1", "can be a Verilog-A module"));
    const Device* x1 = b->device(&Cell::black_boxes, "X1").device;
    ASSERT_NE(x1, nullptr);
    ASSERT_NE(x1->model, kNoId);
    // the card gives its parameters
    EXPECT_NE(b->circuit.models[x1->model].card, nullptr);
    EXPECT_EQ(value(b->circuit.models[x1->model].param("gain")), 10.0);

    b = build(".hdl 'amp.va'\nX1 a b amp\n");
    EXPECT_EQ(b->circuit.errors, 0u);
    EXPECT_TRUE(b->has_problem("X1", "can be a Verilog-A module"));

    b = build(".prot freelib\nx1234\n.unprot\nX1 a b amp\nM1 a b 0 0 nch l=1u w=1u\n");
    EXPECT_EQ(b->circuit.errors, 0u);
    EXPECT_TRUE(b->has_problem("X1", "encrypted text"));
    EXPECT_TRUE(b->has_problem("M1", "encrypted text"));

    // (the block can also have a subckt of the name of a card)
    b = build(".prot freelib\nx1234\n.unprot\n.model amp nmos level=1\nX1 a b amp\n");
    EXPECT_EQ(b->circuit.errors, 0u);

    b = build(".model amp nmos level=1\nX1 a b amp\n");
    EXPECT_EQ(b->circuit.errors, 1u);
    EXPECT_TRUE(b->has_problem("X1", "no visible definition of subckt `amp`"));
}

// A device keeps the name of a model that has no card, and each missing model
// is one error for the lines of one kind.
TEST(Elaborate, AModelWithoutACard) {
    auto b = build(".param rval=2k\n"
                   ".model used nmos level=1\n"
                   "M1 d g 0 0 nch w=1u l=30n\n"
                   "M2 d g 0 0 NCH w=1u l=30n\n"
                   "Q1 d g 0 nch\n"
                   "Q2 d g 0 used 2\n"
                   "D1 d 0 dio 2\n"
                   "R1 a b rppoly w=1u l=2u\n"
                   "R2 a b rppoly r=1k\n"
                   "R3 a b rval\n"
                   "C1 a b cmim 1p\n");
    const Circuit& c = b->circuit;
    EXPECT_EQ(b->model_name(&Cell::mosfets, "M1"), "nch, no card");
    EXPECT_EQ(b->model_name(&Cell::mosfets, "M2"), "nch, no card");
    EXPECT_EQ(b->model_name(&Cell::bjts, "Q1"), "nch, no card");
    EXPECT_EQ(b->model_name(&Cell::bjts, "Q2"), "used, no card");
    EXPECT_EQ(b->model_name(&Cell::diodes, "D1"), "dio, no card");
    // A word that is no parameter and no card is the name of a model
    EXPECT_EQ(b->model_name(&Cell::resistors, "R1"), "rppoly, no card");
    EXPECT_EQ(b->model_name(&Cell::resistors, "R2"), "rppoly, no card");
    EXPECT_EQ(b->model_name(&Cell::capacitors, "C1"), "cmim, no card");
    EXPECT_EQ(b->model_name(&Cell::resistors, "R3"), "none");
    EXPECT_FALSE(b->device(&Cell::resistors, "R1").device->has_value);
    EXPECT_EQ(b->device(&Cell::resistors, "R2").device->value, 1000.0);
    EXPECT_EQ(b->device(&Cell::resistors, "R3").device->value, 2000.0);
    EXPECT_TRUE(close_to(b->device(&Cell::capacitors, "C1").device->value, 1e-12));

    EXPECT_TRUE(b->has_problem("M1", "no NMOS or PMOS card `nch`"));
    EXPECT_TRUE(b->has_problem("Q1", "no NPN or PNP card `nch`"));
    EXPECT_TRUE(b->has_problem("Q2", "the model `used` is of the type `nmos`"));
    EXPECT_TRUE(b->has_problem("D1", "no D card `dio`"));
    EXPECT_TRUE(b->has_problem("R1", "no R card `rppoly`, nor a parameter"));
    EXPECT_TRUE(b->has_problem("C1", "no C card `cmim`, nor a parameter"));
    EXPECT_EQ(c.errors, 6u);
}

// A problem is there once for all the instances, with the first one that has it.
TEST(Elaborate, AProblemOfManyInstances) {
    std::string text = ".subckt bad a r=400\nR1 a 0 '10**r'\n.ends\n";
    for (int k = 0; k < 1500; ++k) text += "X" + std::to_string(k) + " n bad\n";
    auto b = build(text + "Xx n bad r=500\nXy n bad r=1\nR9 n 0 'max(1)'\n");
    const Circuit& c = b->circuit;
    EXPECT_EQ(c.errors, 2u);
    EXPECT_EQ(c.warnings, 0u);
    ASSERT_EQ(c.problems.size(), 2u);
    const ElabProblem& of_cell = c.problems[0];
    EXPECT_EQ(of_cell.kind, ElabProblem::Kind::BadValue);
    EXPECT_EQ(of_cell.path, "X0.R1");
    EXPECT_EQ(of_cell.value, "r");
    EXPECT_EQ(of_cell.def, c.cells[0].def);
    EXPECT_EQ(of_cell.at.line, 3u);
    EXPECT_EQ(of_cell.lines, 1u);
    EXPECT_EQ(of_cell.count, 1501u);
    ASSERT_EQ(of_cell.cells.size(), 1u); // (that with r=1 is another cell)
    EXPECT_EQ(of_cell.cells[0].cell, 0u);
    EXPECT_EQ(of_cell.cells[0].line, of_cell.line);
    EXPECT_EQ(c.problems[1].path, "R9");
    EXPECT_EQ(c.problems[1].def, nullptr);
    EXPECT_EQ(c.problems[1].count, 1u);
    EXPECT_EQ(c.count(&Cell::resistors), 1503u);
}

// What the lines name and the deck does not have is one problem for all of them. A line that
// names it twice is one line.
TEST(Elaborate, AProblemOfManyLines) {
    auto b = build(".subckt inv a y\n"
                   "M1 y a 0 0 nch w='2*wn' l=30n ad='WN*lx'\n"
                   "M2 y a 0 0 NCH w=wn l=lx\n"
                   ".ends\n"
                   "X1 a b inv\nX2 b c inv\nR1 a 0 'wn+1'\n");
    const Circuit& c = b->circuit;
    std::vector<std::string> found;
    for (const ElabProblem& p : c.problems) {
        found.push_back(std::string(kind_name(p.kind)) + " " + p.path + " " + p.value + ": " +
                        p.message + " " + std::to_string(p.lines) + " " + std::to_string(p.count));
    }
    // (a size that fails does not hide that the model has no card)
    EXPECT_EQ(found, (std::vector<std::string>{
                         "undefined_param X1.M1 W: undefined parameter `wn` 3 5",
                         "unresolved_model X1.M1 : no NMOS or PMOS card `nch`, nor bins `nch.N`, "
                         "on the instance path of the MOSFET 2 4",
                         "undefined_param X1.M2 L: undefined parameter `lx` 1 2",
                     }));
    EXPECT_EQ(c.errors, 3u);
    std::vector<std::string> of_wn; // the first line of each cell
    for (const ElabProblem::InCell& at : c.problems[0].cells) {
        of_wn.push_back(std::to_string(at.cell) + " " + std::string(at.line->name()));
    }
    EXPECT_EQ(of_wn, (std::vector<std::string>{"0 M1", "1 R1"}));

    // In another definition, in another letter case, in several cells of a definition
    b = build(".model dn d\n"
              ".subckt s a b w=1\n"
              "M1 a b 0 0 pch w=w l=1\nM2 a b 0 0 PCH w=w l=1\nD1 a b dn\nQ1 a b 0 dn\nR1 a b w\n"
              ".ends\n"
              "X1 1 0 s\nX2 1 0 s w=2\nM4 1 1 0 0 pch w=1 l=1\n");
    ASSERT_EQ(b->circuit.problems.size(), 2u);
    const ElabProblem& missing = b->circuit.problems[0];
    EXPECT_EQ(missing.kind, ElabProblem::Kind::MissingModel);
    EXPECT_EQ(missing.path, "X1.M1");
    EXPECT_EQ(missing.lines, 3u);
    EXPECT_EQ(missing.count, 5u);
    EXPECT_EQ(b->circuit.problems[1].kind, ElabProblem::Kind::WrongModel);
    EXPECT_EQ(b->circuit.problems[1].path, "X1.Q1");
    EXPECT_EQ(b->circuit.problems[1].count, 2u);
}

// A name is undefined in the instances that lack it only, whatever place of a line reads it: the
// words before the `r=` of an R line too, and the word in the place of its model, which is the
// value without a card of that name (elab/rcl_line.h).
TEST(Elaborate, AnUndefinedNameInSomeInstances) {
    const auto found = [](const std::string& deck) {
        std::string out;
        const std::unique_ptr<Built> b = build(deck);
        for (const ElabProblem& p : b->circuit.problems) {
            out += std::string(kind_name(p.kind)) + " " + p.path + " " + std::to_string(p.count);
            out += "\n";
        }
        return out;
    };
    EXPECT_EQ(found(".subckt s a b\nR1 a b k\n.ends\n"
                    ".subckt with a b k=1\nXs a b s\n.ends\n"
                    ".subckt without a b\nXs a b s\n.ends\n"
                    "X1 1 0 with\nX2 1 0 without\nX3 1 0 with k=2\nX4 1 0 without\n"),
              "unresolved_model X2.Xs.R1 2\n");
    const std::string calls = ".ends\nX1 1 0 s rv=1k\nX2 1 0 s\nX3 1 0 s rv=2k\n";
    EXPECT_EQ(found(".subckt s a b\nR1 a b rv r=5k\nR2 a b 'rv*2' r=5k\n" + calls),
              "unresolved_model X2.R1 1\nundefined_param X2.R2 1\n");
    EXPECT_EQ(found(".subckt s a b\nR1 a b rv 2m\n" + calls), "unresolved_model X2.R1 1\n");
}

// Each kind of problem, with the line that it is about
TEST(Elaborate, TheKindsOfTheProblems) {
    struct Row {
        const char* text;
        const char* problem; // its kind, and its line in the deck
    };
    const std::string deep = [] {
        std::string text;
        for (std::size_t k = 0; k < kMaxHierarchyDepth; ++k) {
            const std::string n = std::to_string(k);
            text += ".subckt s" + n + " a\nX1 a s" + std::to_string(k + 1) + "\n.ends\n";
        }
        return text + ".subckt s256 a\nR1 a 0 1\n.ends\nX1 a s0\n";
    }();
    for (const Row& row : std::vector<Row>{
             {"R1 a 0 1k m=2 3\n", "parser_error 2"},
             {"R1 a 0 {2}\n", "parser_error 2"},
             {"R1 a 0 'nowhere*2'\n", "undefined_param 2"},
             {"R1 a 0 'nowhere(2)'\n", "undefined_function 2"},
             {"R1 a 0 'agauss(1k,1,1)'\n", "statistical_in_element 2"},
             {"R1 a 0 opt1(1k,1,2k)\n", "undefined_function 2"},
             {".param p='agauss(1,1,1)*2'\nR1 a 0 p\n", "statistical_in_param 2"},
             {".param p='q*2'\n", "undefined_param 2"},
             {"R1 a 0 'max(1)'\n", "value_error 2"},
             {"R1 a 0 1 m=0\n", "m_not_positive 2"},
             {".model n nmos\nM1 a a 0 0 n l=1u w=1u m=0\n", "m_not_positive 3"},
             {".model n nmos\nM1 a a 0 0 n l=0 w=1u\n", "value_error 3"},
             {"M1 a a 0 0 nch l=1u w=1u\n", "unresolved_model 2"},
             {"Q1 a a 0 nmod\n.model nmod nmos\n", "wrong_model_type 2"},
             {".model n.1 nmos lmin=1u lmax=2u wmin=1u wmax=2u\nM1 a a 0 0 n l=1u w=9u\n",
              "no_bin 3"},
             {".model n.1 nmos lmin=1u lmax=2u\nM1 a a 0 0 n l=1u w=9u\n", "bin_limits 3"},
             {".model lm l level=1\nL1 a 0 1n lm\n", "inductor_model_level 3"},
             {".model rm r\nR1 a 0 1k rm\n", "name_then_model 3"},
             {".model n nmos\nM1 a b c d e f g h n l=1u w=1u\n", "node_count 3"},
             {"R1 a 0 1\nr1 a 0 1\n", "duplicate_element 3"},
             {"K1 L1 L2 0.5\nL1 a 0 1n\n", "unresolved_device 2"},
             {"F1 a 0 V1 2\n", "unresolved_device 2"},
             {"X1 a b nowhere\n", "unresolved_subckt 2"},
             {".subckt s a\nR1 a 0 1\n.ends\nX1 a b s\n", "port_count_mismatch 5"},
             {".subckt s a\nX1 a s\n.ends\nX1 a s\n", "subckt_cycle 3"},
             {deep.c_str(), "hierarchy_too_deep 768"},
             {".if (nowhere)\nR1 a 0 1\n.endif\n", "if_condition 2"},
             {"R1 a 0 1\n.connect a a\n", "connect 3"},
             {"R1 a 0 1\n.ic v(z)=1\n", "start_voltage 3"},
             {".tran 0 1n\n", "analysis_values 2"},
             {"V1 a 0 0 pwl pwlfile='f'\n", "not_in_circuit 2"},
             {"J1 a b c jm\n", "unresolved_model 2"},
         }) {
        const std::unique_ptr<Built> b = build(row.text);
        std::string found;
        for (const ElabProblem& p : b->circuit.problems) {
            found += (found.empty() ? "" : ", ") + std::string(kind_name(p.kind)) + " " +
                     std::to_string(p.at.line);
        }
        EXPECT_EQ(found, row.problem) << std::string(row.text).substr(0, 200);
    }
    ElabOptions options;
    options.max_lines = 0; // as many as the netlist has
    const std::unique_ptr<Built> b =
        build(".subckt a p k=1\nR1 p 0 k\nR2 p 0 k\n.ends\nX1 1 a\nX2 1 a k=2\n", options);
    ASSERT_EQ(b->circuit.problems.size(), 1u);
    EXPECT_EQ(b->circuit.problems[0].kind, ElabProblem::Kind::TooLarge);
    EXPECT_EQ(b->circuit.problems[0].path, "X2.R1");
}

// A file or a statement with an error can define what is missing, and the message says so. With an
// encrypted block HSPICE can run the deck: a warning. A problem that no definition removes is as
// before.
TEST(Elaborate, WhatAPartThatIsNotReadCanDefine) {
    const std::string lines = "R1 a 0 'nowhere*2'\n"
                              "R2 a 0 'nofunc(2)'\n"
                              "X1 a s w='w*2'\n"
                              ".subckt s a w=1\nR1 a 0 w\n.ends\n"
                              "D1 a 0 dio\n"
                              "F1 a 0 V1 2\n"
                              "X2 a cell\n"
                              ".tran 1n 'tend*2'\n"
                              "R3 a 0 1 m=0\n";
    const struct {
        std::string part;
        const char* note; // of each problem but the last one
        bool is_error;
    } rows[] = {
        {"", "", true},
        {".include 'nosuch.inc'\n", "; a file or a statement that could not be read can define it",
         true},
        {".param q 1\n", "; a file or a statement that could not be read can define it", true},
        // (these errors hide no name)
        {".param time=1 q={1}\n.data d x\n1 2 3\n.enddata\nR9 a 0 1 m=2 3\n", "", true},
        {".prot freelib\nx1234\n.unprot\n", "; encrypted text, which is not read, can define it",
         false},
    };
    for (const auto& row : rows) {
        SCOPED_TRACE(row.part);
        auto b = build(lines + row.part);
        std::vector<std::string> kinds;
        for (const ElabProblem& p : b->circuit.problems) {
            if (p.kind == ElabProblem::Kind::ParserError) continue;
            const bool has_note = p.kind != ElabProblem::Kind::Multiplier;
            const std::string note = has_note ? row.note : "";
            const std::size_t end = p.message.find("; ");
            EXPECT_EQ(end == std::string::npos ? "" : p.message.substr(end), note) << p.message;
            EXPECT_EQ(p.is_error, row.is_error || !has_note) << p.message;
            kinds.push_back(kind_name(p.kind));
        }
        std::sort(kinds.begin(), kinds.end());
        EXPECT_EQ(kinds, (std::vector<std::string>{"analysis_values", "m_not_positive",
                                                   "override_self", "undefined_function",
                                                   "undefined_param", "unresolved_device",
                                                   "unresolved_model", "unresolved_subckt"}));
    }
}

// A file that is included twice in a level gives each of its lines twice: one problem for all of
// them. A second line of a name in the file is a problem of its own.
TEST(Elaborate, AFileThatIsIncludedTwice) {
    TempFolder folder;
    folder.write("some.inc", "R2 a 0 1\nR3 a 0 1\nR4 a 0 1\nR1 b 0 1\n");
    const Built b(folder
                      .write("deck.sp", "* test\nR1 a 0 1\n.include 'some.inc'\n"
                                        ".include 'some.inc'\n")
                      .string());
    const std::vector<ElabProblem>& found = b.circuit.problems;
    ASSERT_EQ(found.size(), 2u);
    EXPECT_STREQ(kind_name(found[0].kind), "duplicate_element");
    EXPECT_EQ(found[0].path, "R1");
    EXPECT_EQ(found[0].lines, 1u);
    EXPECT_STREQ(kind_name(found[1].kind), "file_included_twice");
    EXPECT_EQ(found[1].path, "R2");
    EXPECT_EQ(found[1].lines, 3u);
    EXPECT_TRUE(test_kit::contains(found[1].message, "some.inc` is included twice in this level"))
        << found[1].message;
}

// HSPICE evaluates each parameter that is in effect in an instance, read or not: the values that
// the X line passes, and the last statement of each other name. It rejects an undefined name, not
// a value that is no number (decks `pass_*`, `eff_*` and `default_*` of
// tests/hspice).
TEST(Elaborate, TheParametersInEffect) {
    // One problem each: its kind, its line and the value
    const auto found = [](const std::string& deck) {
        std::string out;
        const std::unique_ptr<Built> b = build(deck);
        for (const ElabProblem& p : b->circuit.problems) {
            out += (out.empty() ? "" : ", ") + std::string(kind_name(p.kind)) + " " +
                   std::to_string(p.at.line) + (p.value.empty() ? "" : " ") + p.value;
        }
        return out;
    };
    using Rows = std::vector<std::pair<std::string, std::string>>;
    for (const auto& [values, problem] : Rows{
             {"w='nope*2'", "undefined_param 5 w"},
             {"q='nope*2'", "undefined_param 5 q"},
             {"w=nope", "undefined_param 5 w"},
             {"w='nofunc(2)'", "undefined_function 5 w"},
             {"w='max(1)'", "value_error 5 w"},
             {"w='w*2'", "override_self 5 w"},
             {"w='l' l='w'", "value_error 5 w"},
             {"w='2*agauss(1,0.1,3)'", "statistical_in_param 5"},
             {"w='1/0'", ""},
             {"w='time*2'", ""},
             {"w=str('nope')", ""},
             {"m='nope*2'", "undefined_param 5 m"},
         }) {
        EXPECT_EQ(found(".subckt s p w=2 l=3\nR1 p 0 1\n.ends\nX1 a s " + values + "\n"), problem)
            << values;
    }
    // In the body, in place of BODY
    for (const auto& [body, problem] : Rows{
             {".param z='nope*2'", "undefined_param 3 z"},
             {".param z='nofunc(2)'", "undefined_function 3 z"},
             {".param z='z*2'", "value_error 3 z"},
             {".param z='y' y='z'", "value_error 3 z, value_error 3 y"},
             {".param z='agauss(1,0.1,3)'", "statistical_in_param 3"},
             {".param z='1/0'", ""},
             {".param z='time*2'", ""},
             {".param z='nope*2'\n.param z=1", ""},
             {".param z=1\n.param z='nope*2'", "undefined_param 4 z"},
             {".if (0)\n.param z='nope*2'\n.endif", ""},
             {".if (1)\n.param z='nope*2'\n.endif", "undefined_param 4 z"},
             {".if (1)\n.param z='nope*2'\n.endif\n.param z=1", ""},
             {".param f(x)='nope*x'", ""},
             {".param g(x)='agauss(x,0.1,3)'", ""},
         }) {
        const std::string cell = ".subckt s p\n" + body + "\nR1 p 0 1\n.ends\n";
        EXPECT_EQ(found(cell + "X1 a s\n"), problem) << body;
        EXPECT_EQ(found(cell + "R1 a 0 1\n"), "") << body;
        // The value that the X line passes replaces the statements of `z`.
        EXPECT_EQ(found(cell + "X1 a s z=3\n"), "") << body;
        // The top level has the same rule, but for a ring, which HSPICE runs.
        if (body.find("y=") == std::string::npos) {
            std::string at_top = problem;
            if (!problem.empty()) --at_top[problem.find_first_of("0123456789")];
            EXPECT_EQ(found(body + "\nR1 a 0 1\n"), at_top) << body;
        }
    }
    EXPECT_EQ(found(".param z='y' y='z'\nR1 a 0 1\n"), "");
    // A default
    const std::string cell = ".subckt s p w='nope*2'\nR1 p 0 1\n.ends\n";
    EXPECT_EQ(found(cell + "X1 a s\n"), "undefined_param 2 w");
    EXPECT_EQ(found(cell + "X1 a s w=3\n"), "");
    EXPECT_EQ(found(".subckt s p w='nope*2'\n.param w=3\nR1 p 0 1\n.ends\nX1 a s\n"), "");
    // A name that only a later run defines
    EXPECT_EQ(found(".param z='k*2'\nR1 a 0 1\n.alter\n.param k=3\n"), "undefined_param 2 z");
    // Also where the top level has the name, which wins
    EXPECT_EQ(found(".param w=5\n" + cell + "X1 a s\n"), "undefined_param 3 w");
    EXPECT_EQ(found(".param w=5\n.subckt s p w=2\nR1 p 0 w\n.ends\nX1 a s w='nope*2'\n"),
              "undefined_param 6 w");
}

// The first instance does not have the problem: the walk must not take the next one for it.
TEST(Elaborate, AParameterInEffectInSomeInstances) {
    auto b = build(".subckt s p w='nope*2'\nR1 p 0 1\n.ends\n"
                   "X1 a s w=3\nX2 a s\nX3 a s w=4\nX4 a s\n");
    ASSERT_EQ(b->circuit.problems.size(), 1u);
    EXPECT_EQ(b->circuit.problems[0].path, "X2");
    EXPECT_EQ(b->circuit.problems[0].count, 2u);
    b = build(".subckt s p w=2\nR1 p 0 1\n.ends\n"
              ".subckt mid p\nx1 p s w='k*2'\n.ends\n"
              "X1 a mid k=3\nX2 a mid\n");
    ASSERT_EQ(b->circuit.problems.size(), 1u);
    EXPECT_EQ(b->circuit.problems[0].path, "X2.x1");
    EXPECT_EQ(b->circuit.problems[0].count, 1u);
}

// HSPICE rejects a multiplier of zero or less (decks `elem_m_zero`,
// `m_expr_zero`) and a name that two lines of a level have (`elem_dup_name`,
// `hier_dup_instance`), but only where an instance reads them
// (`elem_m_zero_unused`, `elem_dup_name_unused`).
TEST(Elaborate, LinesThatHspiceRejects) {
    auto b = build(".param z=0\n"
                   ".subckt unused a b\nr1 a b 1 m=0\nr1 a b 1\n.ends\n"
                   ".subckt s a b\nr1 a b 1\nR1 a b 2\nc1 a b 1p m=-1\n.ends\n"
                   "x1 1 0 s\nx2 1 0 s m=z\nX2 1 0 s\n"
                   ".if (z)\nr5 1 0 1\n.else\nr5 1 0 2\n.endif\n");
    const Circuit& c = b->circuit;
    EXPECT_TRUE(b->has_problem("x2", "`m=0` is a multiplier of zero or less"));
    EXPECT_TRUE(b->has_problem("X2", "line 13 has this name already"));
    EXPECT_TRUE(b->has_problem("x1.R1", "line 8 has this name already"));
    EXPECT_TRUE(b->has_problem("x1.c1", "`m=-1` is a multiplier of zero or less"));
    EXPECT_EQ(c.problems.size(), 4u);
    EXPECT_EQ(c.errors, 4u);
    // the devices stay
    EXPECT_EQ(c.count(&Cell::resistors), 3 * 2u + 1);

    // Of two `m=` on a line the last one counts (deck `m_twice`).
    b = build(".subckt s a\nr1 a 0 1\n.ends\nx1 1 s m=0 m=2\nx2 1 s m=2 M='1-1'\n"
              "r1 1 0 1 m=0 m=2\nr2 1 0 1 m=2 m=0\n");
    EXPECT_TRUE(b->has_problem("x2", "`m=0` is a multiplier of zero or less"));
    EXPECT_TRUE(b->has_problem("r2", "`m=0` is a multiplier of zero or less"));
    EXPECT_EQ(b->circuit.problems.size(), 2u);
}

// A parameter of a model card that cannot be computed is one problem, however
// many devices use the card.
TEST(Elaborate, AProblemOfACard) {
    auto b = build(".model nch nmos vth0=nowhere tox=2n\n"
                   ".subckt s a w=1u\nM1 a a 0 0 nch l=1u w=w\n.ends\n"
                   "X1 a s\nX2 a s w=2u\nX3 a s\nM1 a a 0 0 nch l=1u w=1u\n");
    const Circuit& c = b->circuit;
    EXPECT_EQ(c.cells.size(), 3u);
    EXPECT_EQ(c.errors, 1u);
    EXPECT_TRUE(b->has_problem("X1.M1", "vth0: undefined parameter `nowhere`"));
    EXPECT_EQ(c.problems[0].at.line, 2u);
    EXPECT_EQ(c.problems[0].line, nullptr);
    ASSERT_EQ(c.models.size(), 1u);
    EXPECT_EQ(c.models[0].params.size(), 1u);
}

// A size that cannot be computed leaves the MOSFET without a model: one
// problem, not another one for its parameter.
TEST(Elaborate, ASizeThatFailsIsOneProblem) {
    auto b = build(".model nch nmos level=54\n"
                   "M1 a b 0 0 nch l=1u w=nowhere ad=none\n");
    EXPECT_TRUE(b->has_problem("M1", "W: undefined parameter"));
    EXPECT_TRUE(b->has_problem("M1", "ad: undefined parameter"));
    EXPECT_EQ(b->circuit.errors, 2u);
    // two values of a line that fail with the same words
    b = build("G1 a 0 poly(2) b 0 c 0 nowhere nowhere\n");
    EXPECT_TRUE(b->has_problem("G1", "coefficient: undefined parameter"));
    EXPECT_EQ(b->circuit.errors, 1u);
}

// A value before the model name: HSPICE rejects an R line (it reads the value
// as a third node; deck `res_name_model`) and gives a C line the value 0 with a
// warning (`cap_name_model`).
TEST(Elaborate, ValueBeforeTheModel) {
    auto b = build(".model rmod r\n.model cmod c\n.param rval=1k cval=1p\n"
                   "R1 a b rval rmod\n"
                   "C1 a b cval cmod\n");
    EXPECT_EQ(b->circuit.errors, 1u);
    EXPECT_EQ(b->circuit.warnings, 1u);
    EXPECT_TRUE(b->has_problem("R1", "reads it as a third node"));
    EXPECT_TRUE(b->has_problem("C1", "uses a capacitance of 0"));
    const PassiveDevice& c1 = b->root().capacitors.at(0);
    EXPECT_TRUE(c1.has_value);
    EXPECT_EQ(c1.value, 0.0);
}

// The limit is on the lines read, so it is the same for equal instances.
// (the netlist of the first deck has eight lines)
TEST(Elaborate, LineLimit) {
    ElabOptions options;
    options.max_lines = 2;
    const std::string four = ".subckt four a r=1\n"
                             "R1 a 0 r\nR2 a 0 1\nR3 a 0 1\nR4 a 0 1\n"
                             ".ends\n";
    auto b = build(four + "X1 a four\nX2 a four\nX3 a four\nX4 a four\n", options);
    EXPECT_EQ(b->circuit.device_count(), 16u);
    EXPECT_EQ(b->circuit.errors, 0u);
    b = build(four + "X1 a four r=1\nX2 a four r=2\nX3 a four r=3\nX4 a four r=4\n", options);
    EXPECT_EQ(b->circuit.errors, 1u);
    EXPECT_TRUE(b->has_problem("X3", "stops here, after 10 lines"));
    // two instances with their X lines
    EXPECT_EQ(b->circuit.device_count(), 8u);
    EXPECT_EQ(b->root().calls.size(), 2u);

    // A long netlist is not an expansion: each of its lines can be read.
    options.max_lines = 0;
    b = build("R1 a 0 1\nR2 a 0 1\nR3 a 0 1\n", options);
    EXPECT_EQ(b->circuit.errors, 0u);
    EXPECT_EQ(b->circuit.device_count(), 3u);
}

// The top cell of a chip can have thousands of ports: no list of ports or
// of nodes has a limit.
TEST(Elaborate, ManyPorts) {
    const int ports = 20000;
    // eight names on each line, as a netlister writes them
    auto names = [&](const char* prefix) {
        std::string out;
        for (int k = 0; k < ports; ++k) {
            out += (k % 8 == 0 ? "\n+ " : " ") + (prefix + std::to_string(k));
        }
        return out;
    };
    auto b = build(".subckt big" + names("p") + "\n" +
                   "R1 p0 p19999 1k\n"
                   ".ends\n"
                   "X1" +
                   names("n") + "\n+ big\n");
    const Circuit& c = b->circuit;
    EXPECT_EQ(c.errors, 0u);
    EXPECT_EQ(c.warnings, 0u);
    ASSERT_EQ(c.cells.size(), 2u);
    EXPECT_EQ(c.cells[0].ports, static_cast<std::uint32_t>(ports));
    // the ground and one node for each port: a port is the node of the X line
    EXPECT_EQ(c.node_count(), static_cast<FlatNode>(ports) + 1);
    EXPECT_EQ(b->r_node("X1.R1", 0), "n0");
    EXPECT_EQ(b->r_node("X1.R1", 1), "n19999");
}

// 2^40 instances of the lowest level: what is asked of the flat circuit costs
// no more than the cells.
TEST(Elaborate, AHugeHierarchy) {
    std::string text = ".subckt s0 a\nR1 a in 1\nR2 in 0 1\n.ends\n";
    for (int k = 1; k <= 40; ++k) {
        const std::string below = " s" + std::to_string(k - 1) + "\n";
        text += ".subckt s" + std::to_string(k) + " a\nXa a" + below + "Xb a" + below + ".ends\n";
    }
    auto b = build(text + "X1 top s40\n");
    const Circuit& c = b->circuit;
    const Count leaves = Count{1} << 40;
    EXPECT_EQ(c.cells.size(), 42u);
    EXPECT_EQ(c.count(&Cell::resistors), 2 * leaves);
    EXPECT_EQ(c.instance_count(), 2 * leaves);
    EXPECT_EQ(c.node_count(), leaves + 2);
    std::string last = "X1";
    for (int k = 0; k < 40; ++k) last += ".Xb";
    EXPECT_EQ(c.node_name(c.node_count() - 1), last + ".in");
    Instance x;
    ASSERT_TRUE(CircuitIndex(c).find_instance(last, x));
    EXPECT_EQ(x.first_node, leaves + 1);
    EXPECT_EQ(x.depth, 41u);
    EXPECT_EQ(c.node_name(x.ports[0]), "top");
}

// `.connect`: the decks of tests/hspice.
TEST(Elaborate, ConnectJoinsNodesUnderTheNameKept) {
    // `connect_basic`: one node `a`
    auto b = build("v1 a 0 2\nr1 a 0 1k\nr2 b c 1k\nr3 c 0 1k\n.connect a b\n");
    EXPECT_EQ(b->circuit.warnings + b->circuit.errors, 0u);
    EXPECT_EQ(b->nodes(), (Names{"0", "a", "c"}));
    EXPECT_EQ(b->r_node("r2", 0), "a");

    // `connect_chain_rev`: `.connect b c`, then `.connect a b`: one node `b`,
    // also for a line before the statements
    b = build("v1 a 0 2\nr1 b x 1k\nr2 c x 1k\nr3 x 0 1k\n.connect b c\n.connect a b\n");
    EXPECT_EQ(b->nodes(), (Names{"0", "b", "x"}));
    EXPECT_EQ(b->node(&Cell::voltage_sources, "v1", 0), "b");
    EXPECT_EQ(b->r_node("r2", 0), "b");

    // `connect2_two_groups`: two nets keep the name of the older one
    b = build("v1 a 0 2\nr1 b x 1k\nr2 c x 1k\nr3 d x 1k\nr4 x 0 1k\n"
              ".connect a b\n.connect c d\n.connect b d\n");
    EXPECT_EQ(b->nodes(), (Names{"0", "a", "x"}));
    EXPECT_EQ(b->r_node("r3", 0), "a");
}

TEST(Elaborate, ConnectWithGroundPortsAndGlobals) {
    // `connect_ground_first`: `n` is the ground
    auto b = build("v1 a 0 2\nr1 a n 1k\nr2 n 0 1k\n.connect 0 n\n");
    EXPECT_EQ(b->r_node("r1", 1), "0");
    EXPECT_EQ(b->circuit.errors, 0u);
    // `connect_ground_second`: HSPICE rejects it; the net is read as ground
    b = build("v1 a 0 2\nr1 a n 1k\nr2 n 0 1k\n.connect n 0\n");
    EXPECT_EQ(b->r_node("r1", 1), "0");
    EXPECT_EQ(b->circuit.errors, 1u);
    EXPECT_TRUE(b->has_problem("", "joins the ground to the net `n`"));

    // `connect_port_internal`, `connect_subckt_twice`: a net that holds a
    // port is the node of the X line, in each instance
    b = build(".subckt s p q\n.connect n p\nr1 n q 1k\n.ends\n"
              "v1 a 0 2\nx1 a b s\nx2 a c s\n");
    EXPECT_EQ(b->r_node("x1.r1", 0), "a");
    EXPECT_EQ(b->r_node("x2.r1", 0), "a");
    EXPECT_EQ(b->nodes(), (Names{"0", "a", "b", "c"}));

    // `connect_two_ports`: joined, and an error
    b = build(".subckt s p q\n.connect p q\nr1 p 0 1k\n.ends\nx1 a b s\nr2 b 0 1k\n");
    EXPECT_EQ(b->circuit.errors, 1u);
    EXPECT_TRUE(b->has_problem("x1", "joins two ports of subckt `s`"));

    // `connect2_global_used`: the `.global` name is the local net
    b = build(".global vdd\n.subckt s out\n.connect n vdd\nr8 n out 1k\nr9 vdd 0 1meg\n"
              ".ends\nv1 vdd 0 2\nx1 o s\n");
    EXPECT_EQ(b->r_node("x1.r9", 0), "x1.n");
    // `connect3_global_first`: the local name is the `.global` net
    b = build(".global vdd\n.subckt s out\n.connect vdd n\nr1 n out 1k\nr9 vdd 0 1meg\n"
              ".ends\nv1 vdd 0 2\nx1 o s\n");
    EXPECT_EQ(b->r_node("x1.r1", 0), "vdd");
    EXPECT_EQ(b->nodes(), (Names{"0", "vdd", "o"}));
    // `nr_top_local_global`: a top-level net with a local name is not the
    // `.global` net of the subckts
    const std::string cell = ".global vdd\n.subckt s\nr1 vdd 0 1k\n.ends\nx1 s\nr2 vdd 0 1k\n";
    b = build(cell + "v1 a 0 2\n.connect a vdd\n");
    EXPECT_EQ(b->r_node("r2", 0), "a");
    EXPECT_EQ(b->node(&Cell::voltage_sources, "v1", 0), "a");
    EXPECT_EQ(b->r_node("x1.r1", 0), "vdd");
    // `nr_top_ground_global`
    b = build(cell + ".connect 0 vdd\n");
    EXPECT_EQ(b->r_node("x1.r1", 0), "0");
}

TEST(Elaborate, ConnectStatementsThatJoinNothing) {
    // `connect_unused_node`, `connect_same_node`, `connect_hier_name`
    auto b = build("v1 a 0 2\nr1 a 0 1k\nr2 b 0 1k\nx1 a s\n"
                   ".subckt s n\nr1 n 0 1\n.ends\n"
                   ".connect a zz\n.connect a a\n.connect b x1.n\n");
    EXPECT_EQ(b->circuit.errors, 0u);
    EXPECT_EQ(b->circuit.warnings, 3u);
    EXPECT_TRUE(b->has_problem("", "uses the node `zz`"));
    EXPECT_TRUE(b->has_problem("", "names one node twice"));
    EXPECT_TRUE(b->has_problem("", "`x1.n` names a node of another level"));
    EXPECT_EQ(b->nodes(), (Names{"0", "a", "b"}));

    // `connect_if_false`, `connect2_if_false_used`: the statements of the
    // branches taken
    b = build(".param p=0\nv1 a 0 2\nr1 a 0 1k\nr2 b c 1k\nr3 c 0 1k\n"
              ".if (p>0)\n.connect a c\n.else\n.connect a b\n.endif\n");
    EXPECT_EQ(b->r_node("r2", 0), "a");
    EXPECT_EQ(b->nodes(), (Names{"0", "a", "c"}));

    // `connect3_used_by_x`: a node on an X line only is used
    b = build(".subckt s p\nr1 p 0 1k\n.ends\nv1 a 0 2\nx1 b s\n.connect a b\n");
    EXPECT_EQ(b->r_node("x1.r1", 0), "a");
    EXPECT_EQ(b->circuit.warnings, 0u);
}

// Two instances with other joins have other nodes, so they are two cells.
TEST(Elaborate, ConnectInABranch) {
    auto b = build(".subckt s p k=0\nr1 p x 1\nr2 y 0 1\n"
                   ".if (k==1)\n.connect x y\n.elseif (k==2)\n.connect y x\n.endif\n.ends\n"
                   "x1 a s\nx2 a s k=1\nx3 a s k=2\nx4 a s k=3\n");
    EXPECT_EQ(b->circuit.cells.size(), 4u);
    EXPECT_EQ(b->nodes(), (Names{"0", "a", "x1.x", "x1.y", "x2.x", "x3.y", "x4.x", "x4.y"}));
}

// The same names in both instances, but a line on another one of them
TEST(Elaborate, ConnectMovesALine) {
    auto subckt = [](const std::string& name, const std::string& line) {
        return ".subckt " + name + " p k=1\nr1 x 0 1\nr2 y 0 1\n" + line +
               ".if (k==1)\n.connect x n\n.else\n.connect y n\n.endif\n.ends\n";
    };
    auto b = build(".subckt leaf p\nr1 p 0 1\n.ends\n" + subckt("device", "r3 n 0 1\n") +
                   subckt("call", "x3 n leaf\n") +
                   "x1 a device\nx2 a device k=2\nx3 a call\nx4 a call k=2\n");
    EXPECT_EQ(b->r_node("x1.r3", 0), "x1.x");
    EXPECT_EQ(b->r_node("x2.r3", 0), "x2.y");
    EXPECT_EQ(b->r_node("x3.x3.r1", 0), "x3.x");
    EXPECT_EQ(b->r_node("x4.x3.r1", 0), "x4.y");
}

// A MOSFET has its size also when its model is not in the netlist: a design
// without its model library.
TEST(Elaborate, TheSizeOfAMosfetWithoutAModel) {
    auto b = build(".option scale=1u\nM1 d g s b nocard l=1 w=2 nf=4\nM2 d g s b nocard 3 4\n"
                   "M3 d g s b nocard l=nowhere w=2\n");
    ASSERT_EQ(b->root().mosfets.size(), 3u);
    const MosfetDevice& m1 = b->root().mosfets[0];
    EXPECT_EQ(b->model_name(&Cell::mosfets, "M1"), "nocard, no card");
    EXPECT_EQ(m1.l, 1e-6);
    EXPECT_EQ(m1.w, 2e-6);
    EXPECT_EQ(m1.nf, 4.0);
    EXPECT_EQ(b->root().mosfets[1].l, 3 * 1e-6);
    EXPECT_EQ(b->root().mosfets[1].w, 4 * 1e-6);
    EXPECT_EQ(b->root().mosfets[2].l, 0.0);
}

// `.option scale` multiplies the lengths of a line, and the areas by its square. An R and a C line
// have sizes with a card only, and a diode with a card of level 3 (decks `scale_*` of
// tests/hspice).
// `name=value ` for each parameter
std::string params_of(const Device& d) {
    std::string all;
    for (const Param& p : d.params) {
        all += std::string(p.name) + "=" + plain_text(p.value) + " ";
    }
    return all;
}

// Decks `list_*` and `mix_off_after_key`
TEST(Elaborate, AListOfValuesHasAName) {
    auto b = build(".model n nmos\n.model q npn\n.model j njf\n.model d d\n"
                   "R1 a 0 1 tc=1,2\nR2 a 0 1 tc=(1 '1+1') m=2\nR3 a 0 1 tc=5\nC1 a 0 1 ic=3\n"
                   "M1 a b 0 0 n ic=1,2,3 l=1 w=1\nQ1 a b 0 q ic=1 2 off m=2\n"
                   "J1 a b 0 j ic=1,2\nD1 a 0 d ic=1 off\n");
    const Cell& top = b->root();
    EXPECT_EQ(b->circuit.errors, 0u);
    EXPECT_EQ(params_of(top.resistors.at(0)), "tc1=1 tc2=2 ");
    EXPECT_EQ(params_of(top.resistors.at(1)), "tc1=1 tc2=2 m=2 ");
    EXPECT_EQ(params_of(top.resistors.at(2)), "tc1=5 ");
    EXPECT_EQ(params_of(top.capacitors.at(0)), "ic=3 ");
    EXPECT_EQ(params_of(top.mosfets.at(0)), "vds=1 vgs=2 vbs=3 l=1 w=1 ");
    EXPECT_EQ(params_of(top.bjts.at(0)), "vbe=1 vce=2 m=2 ");
    EXPECT_EQ(params_of(top.jfets.at(0)), "vds=1 vgs=2 ");
    EXPECT_EQ(params_of(top.diodes.at(0)), "ic=1 ");
}

// Decks `port_*`
TEST(Elaborate, APortIsASourceWithAnImpedance) {
    auto b = build("P1 a 0 port=1 z0=75 dc 0.5 ac 1 45\nP2 a b 0 port=2 power=dbm\n"
                   "P3 a b 0 c d port=3\nP4 a 0 1\n");
    EXPECT_EQ(b->circuit.errors, 0u);
    const std::vector<SourceDevice>& ports = b->root().port_elements;
    ASSERT_EQ(ports.size(), 4u);
    EXPECT_EQ(ports[0].dc, 0.5);
    EXPECT_EQ(ports[0].ac_phase, 45.0);
    EXPECT_EQ(params_of(ports[0]), "port=1 z0=75 ");
    EXPECT_EQ(ports[1].nodes.size(), 3u);
    ASSERT_EQ(ports[1].expressions.size(), 1u);
    EXPECT_EQ(ports[1].expressions[0].text, "dbm");
    EXPECT_EQ(ports[2].nodes.size(), 5u);
    EXPECT_EQ(ports[3].nodes.size(), 3u); // (a number is a node too)
    EXPECT_FALSE(ports[3].has_dc);
    EXPECT_EQ(build("P1 a b 0 c port=1\n")->netlist.diagnostics.size(), 1u);
}

// Decks `tline_*`, `uline_*`, `wline_*`, `sline_*`, `bline_*`
TEST(Elaborate, ElementsWithAnyNumberOfNodes) {
    auto b = build(".model wm w modeltype=rlgc n=2 lo=1u 0.1u 1u co=2p\n.model um u nl=2\n"
                   ".model sm s fqmodel=table z0=(50,75)\n"
                   "T1 a 0 b 0 z0=50 td=1n ic=1,2,3,4\nT2 a 0 b 0 um l=1\n"
                   "U1 a b 0 c d 0 um l=1m\n"
                   "W1 n=2 a b 0 c d 0 l=1 rlgcmodel=wm nodemap=i1i2o1o2\n"
                   "S1 a b 0 mname=sm type=y\nB1 a b file='chip.ibs' model='out'\nN1 a b\n");
    EXPECT_EQ(b->circuit.errors, 0u);
    const std::vector<Device>& all = b->root().multiports;
    ASSERT_EQ(all.size(), 7u);
    EXPECT_EQ(params_of(all[0]), "z0=50 td=0.000000001 v1=1 i1=2 v2=3 i2=4 ");
    EXPECT_EQ(all[0].model, kNoId);
    EXPECT_EQ(b->circuit.models[all[1].model].name, "um");
    EXPECT_EQ(all[2].nodes.size(), 6u);
    EXPECT_EQ(all[3].nodes.size(), 6u);
    ASSERT_EQ(all[3].expressions.size(), 1u);
    EXPECT_EQ(all[3].expressions[0].text, "i1i2o1o2");
    // a list of a card has one name, and a word of it is no number
    const ModelCard& card = b->circuit.models[all[3].model];
    ASSERT_EQ(card.params.size(), 5u);
    EXPECT_EQ(card.params[2].name, "lo");
    EXPECT_EQ(card.params[2].value, 1e-7);
    ASSERT_EQ(card.words.size(), 1u);
    EXPECT_EQ(card.words[0].text, "rlgc");
    EXPECT_EQ(b->circuit.models[all[4].model].type(), ModelType::S);
    EXPECT_EQ(all[5].expressions[0].text, "chip.ibs");
    EXPECT_EQ(all[6].nodes.size(), 2u);
}

TEST(Elaborate, AnElementWithoutWhatItNeedsIsAnError) {
    for (const char* line : {
             "T1 a 0 b z0=50 td=1n",
             "T1 a 0 b 0 td=1n",
             "T1 a 0 b 0 z0=50",
             "T1 a 0 b 0 50 1n",
             "T1 a 0 b 0 z0=zz td=1n",
             "T1 a 0 b 0 wm l=1",
             "U1 a 0 b 0 um",
             "U1 a 0 b um l=1",
             "U1 a b 0 c 0 um l=1",
             "U1 a 0 b 0 nocard l=1",
             "W1 a 0 b 0 rlgcmodel=wm",
             "W1 a 0 b 0 n=1",
             "W1 a 0 b 0 n=k rlgcmodel=wm",
             "W1 a 0 b n=1 rlgcmodel=wm",
             "W1 a 0 b 0 n=1 umodel=wm",
             "W1 a 0 b 0 n=1 umodel=um rlgcmodel=wm",
             "S1 a b sm",
             "S1 a b mname=wm",
             "S1 mname=sm a b",
             "B1 a b model=out",
             "A1 a b 1",
             "Y1 a b 1",
         }) {
        auto b = build(".param k=1\n.model wm w n=1\n.model um u nl=1\n.model sm s n=2\n" +
                       std::string(line) + "\n");
        EXPECT_GE(b->circuit.errors + b->netlist.diagnostics.size(), 1u) << line;
    }
}

TEST(Elaborate, TheScaleOption) {
    auto b = build(".option scale=0.5\n.model n nmos level=54\n.model d1 d level=1\n"
                   ".model d3 d level=3\n.model rs r rsh=1\n.model cs c cox=1\n.model q npn\n"
                   "M1 d g s b n l=1 w=2 ad=4 AS=8 pd=3 ps=5 nrd=6 sa=7 sb=9 sd=2 sc=1 m=2 nf=2\n"
                   "M2 d g s b n 1 2 4 8 3 5 6 7\nM3 d g s b n l=1 w=2 sa1=2 sb1=4 sw12=6 swx=1\n"
                   "D1 a 0 d1 area=4 pj=2 w=6 l=8\nD2 a 0 d3 4 2 w=6 l=8 lm=2 wm=4 lp=6 wp=8\n"
                   "R1 a 0 rs w=2 l=4 tc1=1\nR2 a 0 1k w=2 l=4\nC1 a 0 cs w=2 l=4\n"
                   "L1 a 0 2\nQ1 c b e q area=4\nX1 a none w=2 l=4\n");
    const auto params = [&](const auto& list, const std::string& name) {
        std::string all;
        for (const Device& d : list) all += d.name() == name ? params_of(d) : "";
        return all;
    };
    const Cell& top = b->root();
    EXPECT_EQ(params(top.mosfets, "M1"), "l=0.5 w=1 ad=1 AS=2 pd=1.5 ps=2.5 nrd=6 sa=3.5 sb=4.5 "
                                         "sd=1 sc=0.5 m=2 nf=2 ");
    EXPECT_EQ(params(top.mosfets, "M2"), "ad=1 as=2 pd=1.5 ps=2.5 nrd=6 nrs=7 ");
    EXPECT_EQ(params(top.mosfets, "M3"), "l=0.5 w=1 sa1=1 sb1=2 sw12=3 swx=1 ");
    EXPECT_EQ(top.mosfets.at(0).l, 0.5);
    EXPECT_EQ(params(top.diodes, "D1"), "area=4 pj=2 w=6 l=8 ");
    EXPECT_EQ(params(top.diodes, "D2"), "area=1 pj=1 w=3 l=4 lm=1 wm=2 lp=3 wp=4 ");
    EXPECT_EQ(params(top.resistors, "R1"), "w=1 l=2 tc1=1 ");
    EXPECT_EQ(params(top.resistors, "R2"), "w=2 l=4 ");
    EXPECT_EQ(params(top.capacitors, "C1"), "w=1 l=2 ");
    EXPECT_EQ(top.inductors.at(0).value, 2.0);
    EXPECT_EQ(params(top.bjts, "Q1"), "area=4 ");
    EXPECT_EQ(params(top.black_boxes, "X1"), "w=2 l=4 ");
}

// The temperature of the circuit, and the one that the values are given for
TEST(Elaborate, Temperatures) {
    auto temperatures = [](const std::string& text) {
        const auto b = build(text + "R1 a 0 1k tc1=0.01\n");
        return std::make_pair(b->circuit.temperature, b->circuit.nominal_temperature);
    };
    EXPECT_EQ(temperatures(""), std::make_pair(25.0, 25.0));
    EXPECT_EQ(temperatures(".option tnom=50\n"), std::make_pair(50.0, 50.0));
    EXPECT_EQ(temperatures(".option tnom=50 tnom=30\n.temp 75 85\n"), std::make_pair(75.0, 30.0));
}

// A line without a DC value has the value of its function at time 0 (decks
// `src_fn_nodc`, `pwl_td`), and the arguments are numbers, at the level of the
// line. Those with a key are parameters; the repeat flag `R` is `R=0`.
TEST(Elaborate, TheFunctionOfASource) {
    auto b = build(".param vdd=2\n"
                   "V1 a 0 pulse(vdd 0 0 1n 1n 5n 'vdd*5n')\n"
                   "V2 b 0 dc 1 pwl(0 0.5 1n vdd td=0.5n)\n"
                   "V3 c 0 pwl(0 0 1n vdd R) td=-0.5n\n"
                   "I1 d 0 sin 0.2 1 1meg 0 0 90\n"
                   "V4 e 0 3\n"
                   "V5 f 0 pulse(0 nowhere)\n"
                   "V6 g 0 sin()\n"
                   "V7 h 0 pwl()\n");
    const Cell& top = b->root();
    using Numbers = std::vector<double>;
    const SourceDevice& v1 = top.voltage_sources.at(0);
    EXPECT_EQ(v1.function, "pulse");
    EXPECT_EQ(v1.function_values, (Numbers{2, 0, 0, 1e-9, 1e-9, 5e-9, 1e-8}));
    EXPECT_FALSE(v1.has_dc);
    EXPECT_EQ(v1.dc, 2.0);
    const SourceDevice& v2 = top.voltage_sources.at(1);
    EXPECT_TRUE(v2.has_dc);
    EXPECT_EQ(v2.dc, 1.0);
    EXPECT_EQ(v2.function_values, (Numbers{0, 0.5, 1e-9, 2}));
    ASSERT_NE(v2.param("td"), nullptr);
    EXPECT_EQ(v2.param("td")->value, 0.5e-9);
    const SourceDevice& v3 = top.voltage_sources.at(2);
    EXPECT_EQ(v3.function_values, (Numbers{0, 0, 1e-9, 2}));
    ASSERT_NE(v3.param("r"), nullptr);
    EXPECT_EQ(v3.param("r")->value, 0.0);
    EXPECT_DOUBLE_EQ(v3.dc, 1.0);
    EXPECT_DOUBLE_EQ(top.current_sources.at(0).dc, 1.2);
    EXPECT_TRUE(top.voltage_sources.at(3).has_dc);
    EXPECT_TRUE(top.voltage_sources.at(3).function.empty());
    // (a value that cannot be computed is 0, so that the others keep their places)
    EXPECT_TRUE(b->has_problem("V5", "undefined parameter"));
    EXPECT_EQ(top.voltage_sources.at(4).function_values.size(), 2u);
    EXPECT_EQ(b->circuit.errors, 1u);
    // (HSPICE was not asked about a function without the arguments it needs)
    EXPECT_TRUE(b->has_problem("V6", "the value of `sin` at time 0 is not known"));
    EXPECT_TRUE(b->has_problem("V7", "the value of `pwl` at time 0 is not known"));
    EXPECT_EQ(b->circuit.warnings, 2u);
}

// A value that reads voltages, currents or the time is an expression with the
// parameters of its level as numbers (deck `rcl_output_var`: HSPICE runs such R
// and C values).
TEST(Elaborate, ValuesThatOnlyASimulationKnows) {
    auto b = build(".param r0=1k vc=0.5 sq(x)='x*x' lin(x)='1+vc*x'\n"
                   "R1 a b 'r0*(1+vc*v(a,b))'\n"
                   "R2 a b r='r0*lin(sq(v(a)))' tc1=0.01\n"
                   "C1 a 0 '1p*v(a)'\n"
                   "E1 c 0 vol='v(a)*r0' max='2*vc'\n"
                   "G1 d 0 cur='vc>1 ? i(V1) : -i(V1)'\n"
                   "E2 e 0 vol='r0*2'\n"
                   "R3 a b '1k*nowhere*v(a)'\n"
                   "V1 a 0 1\n");
    const Cell& top = b->root();
    auto of = [](const auto& device) {
        std::string all;
        for (const Expression& e : device.expressions) {
            all += std::string(e.name) + "={" + e.text + "}";
        }
        return all;
    };
    EXPECT_EQ(of(top.resistors.at(0)), "r={1000*(1+(0.5*v(a,b)))}");
    EXPECT_FALSE(top.resistors.at(0).has_value);
    EXPECT_EQ(of(top.resistors.at(1)), "r={1000*(1+(0.5*(v(a)*v(a))))}");
    EXPECT_NE(top.resistors.at(1).param("tc1"), nullptr);
    EXPECT_EQ(of(top.capacitors.at(0)), "c={1e-12*v(a)}");
    const ControlledSourceDevice& e1 = top.controlled_sources.at(0);
    EXPECT_EQ(of(e1), "vol={v(a)*1000}");
    ASSERT_NE(e1.param("max"), nullptr);
    EXPECT_EQ(e1.param("max")->value, 1.0);
    EXPECT_EQ(of(top.controlled_sources.at(1)), "cur={-i(v1)}");
    // (a constant is a number)
    EXPECT_EQ(of(top.controlled_sources.at(2)), "");
    EXPECT_EQ(top.controlled_sources.at(2).param("vol")->value, 2000.0);
    EXPECT_TRUE(b->has_problem("R3", "undefined parameter"));
    EXPECT_EQ(b->circuit.errors, 1u);
}

// Instances that differ only in what a function of time or an expression reads
// are different cells. HSPICE needs level 3 in the card of an inductor: the
// last `level` counts (decks `ind_model_nolevel`, `ind_level_twice`).
TEST(Elaborate, TheModelOfAnInductorHasLevel3) {
    auto b = build(".model none l l=1n\n.model last l level=3 level=1\n"
                   ".model good l level=1 level=3\n"
                   "L1 a 0 none\nL2 a 0 last\nL3 a 0 good\n");
    EXPECT_TRUE(b->has_problem("L1", "`level`"));
    EXPECT_TRUE(b->has_problem("L2", "`level`"));
    EXPECT_EQ(b->circuit.errors, 2u);
}

// HSPICE evaluates each top-level `.param`, also one that no line reads (deck
// `param_undef_unused`). One of a subckt it does not.
TEST(Elaborate, ATopLevelParameterThatReadsAnUndefinedOne) {
    auto b = build(".param a='2*nowhere' b='a+1' c=1\n"
                   ".subckt s x\n.param d='nowhere'\nR1 x 0 1\n.ends\n"
                   "X1 n s\n");
    ASSERT_EQ(b->circuit.problems.size(), 1u);
    EXPECT_TRUE(b->has_problem("", "a: undefined parameter `nowhere`"));
    EXPECT_EQ(b->circuit.problems[0].at.line, 2u);
    EXPECT_EQ(b->circuit.errors, 1u);
}

TEST(Elaborate, AStatisticalFunctionInAnExpression) {
    auto b = build(".param k='1+agauss(1,0.1,3)'\nR1 a 0 k\n");
    EXPECT_EQ(b->root().resistors.at(0).value, 2.0);
    EXPECT_TRUE(b->has_problem("", "the parameter `k` = `1+agauss(1,0.1,3)` calls `agauss` in an "
                                   "expression, and HSPICE rejects the deck"));
    EXPECT_EQ(b->circuit.errors, 1u);

    // The parameters with such a call, and the functions
    const auto found = [](const std::string& deck) {
        std::string out;
        const std::unique_ptr<Built> made = build(deck);
        for (const ElabProblem& p : made->circuit.problems) {
            EXPECT_EQ(p.kind, ElabProblem::Kind::StatisticalParam) << deck;
            std::vector<std::string> quoted; // `the parameter `k` = `...` calls `agauss` in an`
            for (std::size_t at = 0; (at = p.message.find('`', at)) != std::string::npos; ++at) {
                const std::size_t end = p.message.find('`', at + 1);
                quoted.push_back(p.message.substr(at + 1, end - at - 1));
                at = end;
            }
            if (quoted.size() >= 3) out += quoted[0] + " " + quoted[2] + " ";
        }
        return out;
    };
    EXPECT_EQ(found(".param k=agauss(1,0.1,3) l = GAUSS( 1 , 0.1 , '3' )\n"), "");
    for (const std::string value :
         {"'agauss(1,0.1,3)'", "\"agauss(1,0.1,3)\"", "'1+agauss(1,0.1,3)'", "1+agauss(1,0.1,3)",
          "agauss(1,0.1,3)*2", "-agauss(1,0.1,3)", "(agauss(1,0.1,3))", "'1 ? 2 : agauss(1,0.1,3)'",
          "agauss('agauss(1,0.1,3)',0.1,3)"}) {
        EXPECT_EQ(found(".param k=" + value + "\n"), "k agauss ") << value;
    }
    // A value that a later line replaces, a function of the deck with the name, and the body of a
    // function
    EXPECT_EQ(found(".param k='agauss(1,0.1,3)'\n.param k=2\n"), "");
    EXPECT_EQ(found(".param unif(a,b)='(a+b)/2' k='unif(1,3)'\n"), "");
    EXPECT_EQ(found(".param f(x)='agauss(x,0.1,3)' k='f(1)'\n"), "f agauss ");
    // In the instances
    const std::string body = ".subckt s a k='agauss(1,0.1,3)'\n.param p='2*gauss(1,0.1,3)'\n"
                             "R1 a 0 'k*p'\n.ends\n";
    EXPECT_EQ(found(body + "R1 a 0 1\n"), "");
    EXPECT_EQ(found(body + "X1 a s\nX2 b s\n"), "k agauss p gauss ");
    EXPECT_EQ(found(body + "X1 a s k=agauss(2,0.1,3)\n"), "p gauss ");
    EXPECT_EQ(found(body + "X1 a s k='limit(1,0.1)'\n"), "k limit p gauss ");
}

// ElabOptions::unreached: the other subckts are cells too, with no copies. Those that no line
// calls come first, so that `inner` is read in `outer`.
TEST(Elaborate, TheSubcktsThatTheRootDoesNotReach) {
    const std::string deck = ".subckt used a\nR1 a 0 1\n.ends\n"
                             ".subckt inner a b\nR1 a b '2*nope'\nX1 a none\n.ends\n"
                             ".subckt outer a\nX1 a 0 inner\nX2 a inner\nR1 a 0 '2*nowhere'\n"
                             ".subckt nested b\nR1 b 0 1 m=0\n.ends\n.ends\n"
                             "X1 n used\nR9 n 0 '2*nope'\n.ic v(n)=1\n.op\n";
    ElabOptions options;
    auto alone = build(deck, options);
    EXPECT_EQ(alone->circuit.cells.size(), 2u);
    options.unreached = true;
    auto b = build(deck, options);
    const Circuit& c = b->circuit;
    const auto cells = [](const Circuit& of) {
        std::string all;
        for (const Cell& cell : of.cells) {
            all += (cell.def == nullptr ? "top" : std::string(cell.def->name())) + " " +
                   std::to_string(cell.ports) + " " + std::to_string(cell.copies) + ", ";
        }
        return all;
    };
    EXPECT_EQ(cells(c), "used 1 1, top 0 1, inner 2 0, outer 0 0, nested 0 0, ");
    EXPECT_EQ(b->root().def, nullptr);
    EXPECT_EQ(c.shared_nodes.size(), 1u);
    EXPECT_EQ(b->nodes(), alone->nodes());
    EXPECT_EQ(c.instance_count(), 2u);
    ASSERT_EQ(c.start_voltages().size(), 1u);
    EXPECT_EQ(c.node_name(c.start_voltages()[0].first), "n");
    EXPECT_EQ(c.analyses.size(), 1u);
    EXPECT_EQ(c.errors, alone->circuit.errors);
    EXPECT_EQ(c.warnings, alone->circuit.warnings);
    std::string problems;
    for (const ElabProblem& p : c.problems) {
        problems += std::string(kind_name(p.kind)) + " " + p.path + " " + std::to_string(p.lines) +
                    " " + std::to_string(p.count) + ", ";
    }
    EXPECT_EQ(problems, "undefined_param R9 1 1, unresolved_subckt X1.X1 1 0, "
                        "port_count_mismatch X2 1 0, undefined_param R1 1 0, "
                        "m_not_positive R1 1 0, ");

    // The definition that the line of a black box finds
    const Cell& outer = c.cells.at(3);
    ASSERT_EQ(outer.black_boxes.size(), 1u);
    EXPECT_EQ(outer.black_boxes[0].def, c.cells.at(2).def);
    ASSERT_EQ(c.cells.at(2).black_boxes.size(), 1u);
    EXPECT_EQ(c.cells.at(2).black_boxes[0].def, nullptr);

    // From a subckt, the top level is one of the others
    options.subckt = "outer";
    EXPECT_EQ(cells(build(deck, options)->circuit),
              "inner 2 1, outer 0 1, used 1 0, top 0 0, nested 0 0, ");
}

// What a subckt that the root reaches would be in one that the root does not reach: there is no
// such instance, so nothing is wrong with its lines.
TEST(Elaborate, AnInstanceThatIsNotThere) {
    ElabOptions options;
    options.unreached = true;
    auto b = build(".subckt s a k=1\nR1 a 0 'log(k,1,2)'\n.if (k > 5)\nM1 a a 0 0 nch\n.endif\n"
                   ".ends\n.subckt unused a\nX1 a s k='2*nope'\nX2 a s k=9\n.ends\nX1 n s\n",
                   options);
    std::string problems;
    for (const ElabProblem& p : b->circuit.problems) {
        problems += std::string(kind_name(p.kind)) + " " + std::to_string(p.at.line) + " " +
                    std::to_string(p.count) + ", ";
    }
    EXPECT_EQ(problems, "value_error 3 1, undefined_param 9 0, ");
    EXPECT_EQ(b->circuit.cells.size(), 5u);
}

// The `level` of a card that a line uses is a number as it is written (decks `mdl_level_*` of
// tests/hspice)
TEST(Elaborate, TheLevelOfACard) {
    auto b = build(".param lv=1\n.model a nmos level=lv\n.model b r level='1' rsh=1\n"
                   ".model unused d level=lv\n.model c nmos level=(1)\nM1 d g 0 0 a l=1u w=1u\n"
                   "R1 a 0 b l=1 w=1\nR2 a 0 b l=1 w=2\nM2 d g 0 0 c l=1u w=1u\n");
    std::string problems;
    for (const ElabProblem& p : b->circuit.problems) {
        problems += std::to_string(p.at.line) + " " + p.path + " " + kind_name(p.kind) + " " +
                    p.value + ": " + p.message + "\n";
    }
    const std::string rule = " value_error level: HSPICE takes a plain number only, and rejects "
                             "a name or an expression\n";
    EXPECT_EQ(problems, "3 M1" + rule + "4 R1" + rule);
    EXPECT_EQ(b->circuit.errors, 2u);
    EXPECT_EQ(value(b->circuit.models.at(b->root().mosfets.at(1).model).param("level")), 1.0);
}

// A card is one line and counts once, also where instances give it other values
TEST(Elaborate, TheLinesWithAProblemOfACard) {
    auto b = build(".subckt cell a p=1\n.model n nmos vto=nope tox='p*1n'\n"
                   "M1 a a 0 0 n l=1u w=1u\n.ends\nX1 a cell p=2\nX2 a cell p=3\n");
    EXPECT_EQ(b->circuit.models.size(), 2u);
    ASSERT_EQ(b->circuit.problems.size(), 1u);
    EXPECT_EQ(b->circuit.problems[0].lines, 1u);
    EXPECT_EQ(b->circuit.problems[0].count, 1u);
}

TEST(Elaborate, ACellKeepsWhatItsTextsRead) {
    auto b = build(".option parhier=local\n"
                   ".subckt drive a hi=1\nV1 a 0 pulse(0 hi)\n.ends\n"
                   ".subckt amp a b gain=1\nE1 b 0 vol='v(a)*gain'\n.ends\n"
                   "X1 p drive hi=1\nX2 q drive hi=2\nX3 r drive hi=2\n"
                   "X4 p u amp gain=3\nX5 q v amp gain=4\nX6 q w amp gain=4\n");
    EXPECT_EQ(b->circuit.cells.size(), 5u);
    EXPECT_EQ(b->circuit.errors, 0u);
}

namespace {

std::vector<Instance> instances(const Circuit& circuit) {
    std::vector<Instance> all;
    circuit.for_each_instance([&](const Instance& x) { all.push_back(x); });
    return all;
}

// The text of a device with all that the circuit keeps of it
std::string text(const Device& d) {
    std::string out(d.name());
    out += " model " + std::to_string(d.model) + " m " + short_text(d.m) + " nodes";
    for (NodeId node : d.nodes) out += " " + std::to_string(node);
    for (const Param& p : d.params) out += " " + std::string(p.name) + "=" + short_text(p.value);
    return out;
}
std::string text(const std::vector<Expression>& expressions) {
    std::string out;
    for (const Expression& e : expressions) out += " " + std::string(e.name) + "={" + e.text + "}";
    return out;
}
std::string text(const PassiveDevice& d) {
    return text(static_cast<const Device&>(d)) + (d.has_value ? " " + short_text(d.value) : "") +
           text(d.expressions);
}
std::string text(const SourceDevice& d) {
    std::string out = text(static_cast<const Device&>(d)) + (d.has_dc ? " dc " : " t0 ") +
                      short_text(d.dc) + " " +
                      (d.has_ac ? short_text(d.ac_mag) + " " + short_text(d.ac_phase) : "") +
                      std::string(d.function);
    for (double value : d.function_values) out += " " + short_text(value);
    return out;
}
std::string text(const MosfetDevice& d) {
    return text(static_cast<const Device&>(d)) + " " + short_text(d.l) + " " + short_text(d.w) +
           " " + short_text(d.nf);
}
std::string text(const ControlledSourceDevice& d) {
    std::string out = text(static_cast<const Device&>(d)) + " " + d.kind +
                      std::to_string(static_cast<int>(d.form));
    for (std::uint32_t source : d.sources) out += " by " + std::to_string(source);
    for (double value : d.values) out += " " + short_text(value);
    return out + text(d.expressions);
}
std::string text(const MutualInductorDevice& d) {
    std::string out = text(static_cast<const Device&>(d)) + " " + short_text(d.coupling);
    for (FlatInductor inductor : d.inductors) out += " " + std::to_string(inductor);
    return out;
}

// The devices of a cell, all that an instance has but its place
std::vector<std::string> devices(const Cell& cell) {
    std::vector<std::string> all;
    for_each_list(cell, [&](const auto& list) {
        for (const auto& device : list) all.push_back(text(device));
        all.push_back("");
    });
    return all;
}

} // namespace

// The cells stand for the flat circuit: an elaboration that makes a cell for
// each instance gives the same instances, nodes, devices and model cards.
TEST(Elaborate, TheCellsAreTheFlatCircuit) {
    std::size_t decks = 0, cells = 0, all = 0;
    for (const std::string& path : test_kit::all_decks()) {
        SCOPED_TRACE(path);
        const Built shared(path);
        ElabOptions options;
        options.share_cells = false;
        const Built each(path, options);
        const Circuit& a = shared.circuit;
        const Circuit& b = each.circuit;
        EXPECT_EQ(b.cells.size(), b.instance_count());
        EXPECT_EQ(a.instance_count(), b.instance_count());
        EXPECT_EQ(a.node_count(), b.node_count());
        EXPECT_EQ(a.device_count(), b.device_count());
        EXPECT_EQ(a.models.size(), b.models.size());
        EXPECT_EQ(a.errors, b.errors);
        EXPECT_EQ(a.warnings, b.warnings);

        const std::vector<Instance> xs = instances(a);
        const std::vector<Instance> ys = instances(b);
        ASSERT_EQ(xs.size(), ys.size());
        for (std::size_t k = 0; k < xs.size(); ++k) {
            EXPECT_EQ(xs[k].path, ys[k].path);
            EXPECT_EQ(xs[k].m, ys[k].m);
            EXPECT_EQ(xs[k].first_node, ys[k].first_node);
            EXPECT_EQ(xs[k].ports, ys[k].ports);
            EXPECT_EQ(xs[k].cell->nodes, ys[k].cell->nodes);
            EXPECT_EQ(devices(*xs[k].cell), devices(*ys[k].cell));
        }
        decks += 1;
        cells += a.cells.size();
        all += b.cells.size();
    }
    EXPECT_GT(decks, 400u);
    EXPECT_LT(cells, all);
}
