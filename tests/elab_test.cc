// The Circuit that `elaborate` makes of small netlists. (tests/expected/circuit*.txt
// holds the circuits of whole decks.)
#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "spice/circuit.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "temp_folder.h"

using namespace spice;

namespace {

// A netlist with its circuit. (The circuit points into the netlist, and
// the netlist into the deck.)
struct Built {
    Deck deck;
    Netlist netlist;
    Circuit circuit;
    bool found = false; // what `elaborate` returned

    // The node of the full name `name`, or kNoId
    NodeId node(const std::string& name) const {
        for (NodeId k = 0; k < circuit.nodes.size(); ++k) {
            if (circuit.node_name(k) == name) return k;
        }
        return kNoId;
    }
    // The device of the path `path` in `list`, or null
    template <class T>
    const T* device(const std::vector<T>& list, const std::string& path) const {
        for (const T& d : list) {
            if (circuit.device_path(d) == path) return &d;
        }
        return nullptr;
    }
    double param(const Device& device, const char* name) const {
        const Param* p = circuit.find_param(device.params, name);
        return p == nullptr ? NAN : p->value;
    }
    bool has_problem(const std::string& path, const std::string& part) const {
        for (const ElabProblem& p : circuit.problems) {
            if (p.path == path && p.message.find(part) != std::string::npos) return true;
        }
        return false;
    }
};

// The circuit of the netlist `text` (a title line is added)
std::unique_ptr<Built> build(const std::string& text, ElabOptions options = ElabOptions()) {
    TempFolder folder;
    auto built = std::make_unique<Built>();
    built->deck = parse_deck({folder.write("deck.sp", "* test\n" + text).string()});
    built->netlist = build_netlist(built->deck);
    built->found = elaborate(built->netlist, options, built->circuit);
    return built;
}

bool close_to(double a, double b) { return std::fabs(a - b) <= 1e-12 * std::fabs(b); }

} // namespace

TEST(Elaborate, FlatCircuit) {
    auto b = build("R1 a b 1k\n"
                   "R2 B gnd 2k\n"
                   "C1 A 0 1p\n"
                   "V1 a GROUND 1.8\n");
    const Circuit& c = b->circuit;
    EXPECT_TRUE(b->found);
    EXPECT_EQ(c.errors, 0u);
    EXPECT_EQ(c.warnings, 0u);
    EXPECT_EQ(c.instances.size(), 1u);
    // the ground, `a` and `b`: a name in any letter case is one node
    EXPECT_EQ(c.nodes.size(), 3u);
    EXPECT_EQ(c.node_name(kGround), "0");
    ASSERT_EQ(c.resistors.size(), 2u);
    ASSERT_EQ(c.capacitors.size(), 1u);
    ASSERT_EQ(c.voltage_sources.size(), 1u);
    EXPECT_EQ(c.device_count(), 4u);
    EXPECT_EQ(c.resistors[0].n1, b->node("a"));
    EXPECT_EQ(c.resistors[0].n2, b->node("b"));
    EXPECT_EQ(c.resistors[1].n1, b->node("b"));
    EXPECT_EQ(c.resistors[1].n2, kGround);
    EXPECT_EQ(c.capacitors[0].n1, b->node("a"));
    EXPECT_EQ(c.capacitors[0].n2, kGround);
    EXPECT_EQ(c.voltage_sources[0].n2, kGround);
    EXPECT_TRUE(c.resistors[0].has_value);
    EXPECT_EQ(c.resistors[0].value, 1000.0);
    EXPECT_EQ(c.voltage_sources[0].dc, 1.8);
    EXPECT_EQ(c.resistors[0].name(), "R1");
    EXPECT_EQ(c.temperature, 25.0);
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
    // the top level, two `pair` and four `rc`
    ASSERT_EQ(c.instances.size(), 7u);
    EXPECT_TRUE(c.instance_path(kTopInstance).empty());
    EXPECT_EQ(c.instance_path(1), "Xp1");
    EXPECT_EQ(c.instance_path(2), "Xp1.X1");
    EXPECT_EQ(c.instances[2].parent, 1u);
    EXPECT_EQ(c.instances[1].parent, kTopInstance);
    ASSERT_NE(c.instances[2].def, nullptr);
    EXPECT_EQ(c.instances[2].def->name(), "rc");
    EXPECT_EQ(c.instances[kTopInstance].def, nullptr);

    // A port is the node of the line; a node inside is one for each instance
    const ResistorDevice* r1 = b->device(c.resistors, "Xp1.X1.R1");
    const ResistorDevice* r2 = b->device(c.resistors, "Xp1.X2.R1");
    const CapacitorDevice* c2 = b->device(c.capacitors, "Xp1.X2.C1");
    ASSERT_NE(r1, nullptr);
    ASSERT_NE(r2, nullptr);
    ASSERT_NE(c2, nullptr);
    EXPECT_EQ(r1->n1, b->node("in"));
    EXPECT_EQ(r1->n2, b->node("Xp1.X1.mid"));
    EXPECT_EQ(r2->n1, b->node("Xp1.n"));
    EXPECT_EQ(r2->n2, b->node("Xp1.X2.mid"));
    EXPECT_EQ(c2->n2, b->node("out"));
    EXPECT_NE(b->node("Xp1.X1.mid"), b->node("Xp1.X2.mid"));
    EXPECT_NE(b->node("Xp2.n"), kNoId);
    EXPECT_NE(b->node("Xp2.n"), b->node("Xp1.n"));
    // ground, in, out, out2; n of each pair; mid of each rc
    EXPECT_EQ(c.nodes.size(), 10u);

    // The values use the parameters of the instance; `m` multiplies down
    EXPECT_EQ(r1->value, 1000.0);
    EXPECT_EQ(r2->value, 10000.0);
    EXPECT_EQ(r1->m, 1.0);
    EXPECT_EQ(r2->m, 3.0);
    const ResistorDevice* deep = b->device(c.resistors, "Xp2.X2.R1");
    ASSERT_NE(deep, nullptr);
    EXPECT_EQ(deep->m, 6.0);
    EXPECT_EQ(c.instances[deep->instance].m, 6.0);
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
    const Circuit& c = b->circuit;
    const ResistorDevice* in_cell = b->device(c.resistors, "X1.R1");
    const ResistorDevice* in_own = b->device(c.resistors, "X2.R1");
    const ResistorDevice* in_gnd = b->device(c.resistors, "X3.R1");
    ASSERT_NE(in_cell, nullptr);
    ASSERT_NE(in_own, nullptr);
    ASSERT_NE(in_gnd, nullptr);
    ASSERT_EQ(c.voltage_sources.size(), 1u);
    // a global node is the same node inside a subckt
    EXPECT_EQ(in_cell->n2, b->node("vdd"));
    EXPECT_EQ(c.voltage_sources[0].n1, b->node("vdd"));
    EXPECT_NE(b->node("X1.inside"), kNoId);
    // a port of the name of a global node is the port
    EXPECT_EQ(in_own->n2, b->node("other"));
    // a port of a name of the ground is the ground, with a warning
    EXPECT_EQ(in_gnd->n2, kGround);
    EXPECT_EQ(c.warnings, 1u);
    EXPECT_EQ(c.errors, 0u);
    EXPECT_TRUE(b->has_problem("X3", "is the ground"));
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
    ASSERT_EQ(c.mosfets.size(), 6u);
    const MosfetDevice& m1 = c.mosfets[0];
    EXPECT_EQ(m1.node_count, 4u);
    EXPECT_EQ(m1.drain(), b->node("d"));
    EXPECT_EQ(m1.gate(), b->node("g"));
    EXPECT_EQ(m1.source(), kGround);
    EXPECT_EQ(m1.bulk(), kGround);
    EXPECT_TRUE(close_to(m1.l, 0.5e-6));
    EXPECT_TRUE(close_to(m1.w, 1e-6));
    EXPECT_EQ(m1.nf, 2.0);
    EXPECT_EQ(m1.m, 4.0);
    ASSERT_NE(m1.model, kNoId);
    EXPECT_EQ(c.models[m1.model].name(), "nch.1");
    EXPECT_EQ(c.models[m1.model].type(), ModelType::Nmos);
    EXPECT_TRUE(close_to(b->param(m1, "NF"), 2.0));
    const Param* vth0 = c.find_param(c.models[m1.model].params, "vth0");
    ASSERT_NE(vth0, nullptr);
    EXPECT_EQ(vth0->value, 0.4);

    // the values by place: L and W, then AD and AS
    const MosfetDevice& m2 = c.mosfets[1];
    EXPECT_TRUE(close_to(m2.l, 2e-6));
    EXPECT_EQ(c.models[m2.model].name(), "nch.2");
    EXPECT_TRUE(close_to(b->param(m2, "ad"), 3e-12));
    EXPECT_TRUE(close_to(b->param(m2, "as"), 4e-12));
    // three nodes: no bulk
    const MosfetDevice& m3 = c.mosfets[2];
    EXPECT_EQ(m3.node_count, 3u);
    EXPECT_EQ(m3.bulk(), kNoId);
    EXPECT_EQ(m3.model, m1.model);

    // The card of a subckt: Xa and Xb have the same values (the card does
    // not read `w`), Xc has others
    ModelId a = c.mosfets[3].model, b_card = c.mosfets[4].model, c_card = c.mosfets[5].model;
    ASSERT_NE(a, kNoId);
    EXPECT_EQ(a, b_card);
    ASSERT_NE(a, c_card);
    EXPECT_EQ(c.models[a].card, c.models[c_card].card);
    const Param* card_vth0 = c.find_param(c.models[c_card].params, "vth0");
    ASSERT_NE(card_vth0, nullptr);
    EXPECT_EQ(card_vth0->value, 0.5);
    // nch.1, nch.2, and two of `loc`
    EXPECT_EQ(c.models.size(), 4u);
}

TEST(Elaborate, SourcesBoundByName) {
    auto b = build(".subckt sense a b\n"
                   "F1 a 0 Vs 2\n"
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
    ASSERT_EQ(c.controlled_sources.size(), 3u);
    ASSERT_EQ(c.mutual_inductors.size(), 1u);
    // The F line names the `Vs` of its own level, which comes after it
    const ControlledSourceDevice& f = c.controlled_sources[0];
    EXPECT_EQ(f.kind, 'F');
    EXPECT_EQ(f.form, ControlledSourceDevice::Form::Linear);
    EXPECT_EQ(f.inputs.count, 1u);
    ASSERT_EQ(f.values.count, 1u);
    EXPECT_EQ(c.values[f.values.first], 2.0);
    std::uint32_t by = c.control_sources[f.inputs.first];
    ASSERT_NE(by, kNoId);
    EXPECT_EQ(c.device_path(c.voltage_sources[by]), "X1.Vs");
    const MutualInductorDevice& k = c.mutual_inductors[0];
    EXPECT_NE(k.l1, kNoId);
    ASSERT_NE(k.l2, kNoId);
    EXPECT_EQ(k.coupling, 0.5);
    EXPECT_EQ(c.device_path(c.inductors[k.l2]), "X1.L2");
    // E: the two nodes that control it
    const ControlledSourceDevice& e = c.controlled_sources[1];
    ASSERT_EQ(e.inputs.count, 1u);
    EXPECT_EQ(c.control_nodes[e.inputs.first], b->node("p"));
    EXPECT_EQ(c.control_nodes[e.inputs.first + 1], b->node("q"));
    // a source that is not there
    EXPECT_EQ(c.control_sources[c.controlled_sources[2].inputs.first], kNoId);
    EXPECT_EQ(c.errors, 1u);
    EXPECT_TRUE(b->has_problem("H1", "no voltage source"));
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
    EXPECT_TRUE(b->found);
    EXPECT_EQ(c.errors, 0u);
    // only the lines of the subckt, with its default parameters; its
    // ports are nodes
    ASSERT_EQ(c.resistors.size(), 2u);
    ASSERT_EQ(c.instances.size(), 1u);
    EXPECT_NE(c.instances[0].def, nullptr);
    EXPECT_EQ(c.nodes.size(), 4u);
    EXPECT_NE(b->node("top"), kNoId);
    EXPECT_NE(b->node("bot"), kNoId);
    EXPECT_EQ(c.resistors.size(), 2u);
    EXPECT_EQ(c.resistors[0].value, 2000.0);

    options.subckt = "nosuch";
    EXPECT_FALSE(build(text, options)->found);
}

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
    EXPECT_TRUE(b->has_problem("X1", "no definition of subckt"));
    EXPECT_TRUE(b->has_problem("X2", "1 node(s)"));
    EXPECT_TRUE(b->has_problem("R1", "undefined parameter"));
    EXPECT_TRUE(b->has_problem("D1", "no model"));
    // the instance that can be followed, and the devices with a problem
    EXPECT_EQ(c.instances.size(), 2u);
    EXPECT_EQ(c.resistors.size(), 2u);
    EXPECT_EQ(c.diodes.size(), 1u);
    const ResistorDevice* r1 = b->device(c.resistors, "R1");
    ASSERT_NE(r1, nullptr);
    EXPECT_FALSE(r1->has_value);
    ASSERT_EQ(c.diodes.size(), 1u);
    EXPECT_EQ(c.diodes[0].model, kNoId);
}

// A value before the model name: HSPICE rejects an R line (it reads the value
// as a third node; golden `res_name_model`) and gives a C line the value 0
// with a warning (`cap_name_model`).
TEST(Elaborate, ValueBeforeTheModel) {
    auto b = build(".model rmod r\n.model cmod c\n.param rval=1k cval=1p\n"
                   "R1 a b rval rmod\n"
                   "C1 a b cval cmod\n");
    const Circuit& c = b->circuit;
    EXPECT_EQ(c.errors, 1u);
    EXPECT_EQ(c.warnings, 1u);
    EXPECT_TRUE(b->has_problem("R1", "reads it as a third node"));
    EXPECT_TRUE(b->has_problem("C1", "uses a capacitance of 0"));
    const CapacitorDevice* c1 = b->device(c.capacitors, "C1");
    ASSERT_NE(c1, nullptr);
    EXPECT_TRUE(c1->has_value);
    EXPECT_EQ(c1->value, 0.0);
}

TEST(Elaborate, DeviceLimit) {
    ElabOptions options;
    options.max_devices = 10;
    auto b = build(".subckt four a\n"
                   "R1 a 0 1\nR2 a 0 1\nR3 a 0 1\nR4 a 0 1\n"
                   ".ends\n"
                   "X1 a four\nX2 a four\nX3 a four\nX4 a four\n",
                   options);
    const Circuit& c = b->circuit;
    EXPECT_EQ(c.device_count(), 10u);
    EXPECT_EQ(c.errors, 1u);
    EXPECT_TRUE(b->has_problem("", "more than 10 devices"));
}

TEST(Elaborate, ManyProblemsAreCounted) {
    std::string text = ".subckt bad a\nR1 a 0 nowhere\n.ends\n";
    for (int k = 0; k < 1500; ++k) text += "X" + std::to_string(k) + " n bad\n";
    auto b = build(text);
    EXPECT_EQ(b->circuit.errors, 1500u);
    EXPECT_EQ(b->circuit.problems.size(), kMaxProblems);
    EXPECT_EQ(b->circuit.resistors.size(), 1500u);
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
                   "X1" + names("n") + "\n+ big\n");
    const Circuit& c = b->circuit;
    EXPECT_EQ(c.errors, 0u);
    EXPECT_EQ(c.warnings, 0u);
    ASSERT_EQ(b->netlist.top.subckts.size(), 1u);
    EXPECT_EQ(b->netlist.top.subckts[0].def->ports.size(), static_cast<std::size_t>(ports));
    // the ground and one node for each port: a port is the node of the X line
    EXPECT_EQ(c.instances.size(), 2u);
    EXPECT_EQ(c.nodes.size(), static_cast<std::size_t>(ports) + 1);
    const ResistorDevice* r1 = b->device(c.resistors, "X1.R1");
    ASSERT_NE(r1, nullptr);
    EXPECT_EQ(c.node_name(r1->n1), "n0");
    EXPECT_EQ(c.node_name(r1->n2), "n19999");
}

// `.connect`: the decks of scripts/hspice_kit/connect.
TEST(Elaborate, ConnectJoinsNodesUnderTheNameKept) {
    // `connect_basic`: one node `a`
    auto b = build("v1 a 0 2\nr1 a 0 1k\nr2 b c 1k\nr3 c 0 1k\n.connect a b\n");
    const Circuit& c = b->circuit;
    EXPECT_EQ(c.warnings + c.errors, 0u);
    EXPECT_EQ(c.nodes.size(), 3u);
    EXPECT_EQ(b->node("b"), kNoId);
    ASSERT_NE(b->device(c.resistors, "r2"), nullptr);
    EXPECT_EQ(b->device(c.resistors, "r2")->n1, b->node("a"));

    // `connect_chain_rev`: `.connect b c`, then `.connect a b`: one node `b`,
    // also for a line before the statements
    b = build("v1 a 0 2\nr1 b x 1k\nr2 c x 1k\nr3 x 0 1k\n.connect b c\n.connect a b\n");
    EXPECT_EQ(b->node("a"), kNoId);
    EXPECT_EQ(b->circuit.voltage_sources[0].n1, b->node("b"));
    EXPECT_EQ(b->device(b->circuit.resistors, "r2")->n1, b->node("b"));

    // `connect2_two_groups`: two nets keep the name of the older one
    b = build("v1 a 0 2\nr1 b x 1k\nr2 c x 1k\nr3 d x 1k\nr4 x 0 1k\n"
              ".connect a b\n.connect c d\n.connect b d\n");
    EXPECT_EQ(b->circuit.nodes.size(), 3u);
    EXPECT_EQ(b->device(b->circuit.resistors, "r3")->n1, b->node("a"));
}

TEST(Elaborate, ConnectWithGroundPortsAndGlobals) {
    // `connect_ground_first`: `n` is the ground
    auto b = build("v1 a 0 2\nr1 a n 1k\nr2 n 0 1k\n.connect 0 n\n");
    EXPECT_EQ(b->device(b->circuit.resistors, "r1")->n2, kGround);
    EXPECT_EQ(b->circuit.errors, 0u);
    // `connect_ground_second`: HSPICE rejects it; the net is read as ground
    b = build("v1 a 0 2\nr1 a n 1k\nr2 n 0 1k\n.connect n 0\n");
    EXPECT_EQ(b->device(b->circuit.resistors, "r1")->n2, kGround);
    EXPECT_EQ(b->circuit.errors, 1u);
    EXPECT_TRUE(b->has_problem("connect", "joins the ground to the net `n`"));

    // `connect_port_internal`, `connect_subckt_twice`: a net that holds a
    // port is the node of the X line, in each instance
    b = build(".subckt s p q\n.connect n p\nr1 n q 1k\n.ends\n"
              "v1 a 0 2\nx1 a b s\nx2 a c s\n");
    EXPECT_EQ(b->device(b->circuit.resistors, "x1.r1")->n1, b->node("a"));
    EXPECT_EQ(b->device(b->circuit.resistors, "x2.r1")->n1, b->node("a"));
    EXPECT_EQ(b->node("x1.n"), kNoId);

    // `connect_two_ports`: joined, and an error
    b = build(".subckt s p q\n.connect p q\nr1 p 0 1k\n.ends\nx1 a b s\nr2 b 0 1k\n");
    EXPECT_EQ(b->circuit.errors, 1u);
    EXPECT_TRUE(b->has_problem("x1.connect", "joins two ports of subckt `s`"));

    // `connect2_global_used`: the `.global` name is the local net
    b = build(".global vdd\n.subckt s out\n.connect n vdd\nr8 n out 1k\nr9 vdd 0 1meg\n"
              ".ends\nv1 vdd 0 2\nx1 o s\n");
    EXPECT_EQ(b->device(b->circuit.resistors, "x1.r9")->n1, b->node("x1.n"));
    // `connect3_global_first`: the local name is the `.global` net
    b = build(".global vdd\n.subckt s out\n.connect vdd n\nr1 n out 1k\nr9 vdd 0 1meg\n"
              ".ends\nv1 vdd 0 2\nx1 o s\n");
    EXPECT_EQ(b->device(b->circuit.resistors, "x1.r1")->n1, b->node("vdd"));
    EXPECT_EQ(b->node("x1.n"), kNoId);
    // at the top level, the net of a `.global` name is that node in the
    // subckts too (not probed)
    const std::string cell = ".global vdd\n.subckt s\nr1 vdd 0 1k\n.ends\nx1 s\nr2 vdd 0 1k\n";
    b = build(cell + "v1 a 0 2\n.connect a vdd\n");
    EXPECT_EQ(b->device(b->circuit.resistors, "x1.r1")->n1, b->circuit.voltage_sources[0].n1);
    EXPECT_EQ(b->device(b->circuit.resistors, "r2")->n1, b->circuit.voltage_sources[0].n1);
    b = build(cell + ".connect 0 vdd\n");
    EXPECT_EQ(b->device(b->circuit.resistors, "x1.r1")->n1, kGround);
}

TEST(Elaborate, ConnectStatementsThatJoinNothing) {
    // `connect_unused_node`, `connect_same_node`, `connect_hier_name`
    auto b = build("v1 a 0 2\nr1 a 0 1k\nr2 b 0 1k\nx1 a s\n"
                   ".subckt s n\nr1 n 0 1\n.ends\n"
                   ".connect a zz\n.connect a a\n.connect b x1.n\n");
    const Circuit& c = b->circuit;
    EXPECT_EQ(c.errors, 0u);
    EXPECT_EQ(c.warnings, 3u);
    EXPECT_TRUE(b->has_problem("connect", "uses the node `zz`"));
    EXPECT_TRUE(b->has_problem("connect", "names one node twice"));
    EXPECT_TRUE(b->has_problem("connect", "`x1.n` names a node of another level"));
    EXPECT_NE(b->node("b"), b->node("a"));

    // `connect_if_false`, `connect2_if_false_used`: the statements of the
    // branches taken
    b = build(".param p=0\nv1 a 0 2\nr1 a 0 1k\nr2 b c 1k\nr3 c 0 1k\n"
              ".if (p>0)\n.connect a c\n.else\n.connect a b\n.endif\n");
    EXPECT_EQ(b->device(b->circuit.resistors, "r2")->n1, b->node("a"));
    EXPECT_NE(b->node("c"), kNoId);

    // `connect3_used_by_x`: a node on an X line only is used
    b = build(".subckt s p\nr1 p 0 1k\n.ends\nv1 a 0 2\nx1 b s\n.connect a b\n");
    EXPECT_EQ(b->device(b->circuit.resistors, "x1.r1")->n1, b->node("a"));
    EXPECT_EQ(b->circuit.warnings, 0u);
}
