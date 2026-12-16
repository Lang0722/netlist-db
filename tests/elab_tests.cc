// Tests of the elaboration: the Circuit that `elaborate` makes of small
// netlists. (tests/expected/circuit*.txt holds the circuits of whole
// decks.)
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "check.h"
#include "spice/circuit.h"
#include "spice/netlist.h"
#include "spice/parser.h"

using namespace spice;

namespace {

namespace fs = std::filesystem;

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
    fs::path file = fs::temp_directory_path() / "spice_elab_tests.sp";
    std::ofstream(file, std::ios::binary) << "* test\n" << text;
    auto built = std::make_unique<Built>();
    built->deck = parse_deck({file.string()});
    built->netlist = build_netlist(built->deck);
    built->found = elaborate(built->netlist, options, built->circuit);
    fs::remove(file);
    return built;
}

bool close_to(double a, double b) { return std::fabs(a - b) <= 1e-12 * std::fabs(b); }

void test_flat_circuit() {
    auto b = build("R1 a b 1k\n"
                   "R2 B gnd 2k\n"
                   "C1 A 0 1p\n"
                   "V1 a GROUND 1.8\n");
    const Circuit& c = b->circuit;
    CHECK(b->found);
    CHECK(c.errors == 0 && c.warnings == 0);
    CHECK(c.instances.size() == 1);
    // the ground, `a` and `b`: a name in any letter case is one node
    CHECK(c.nodes.size() == 3);
    CHECK(c.node_name(kGround) == "0");
    CHECK(c.resistors.size() == 2 && c.capacitors.size() == 1 && c.voltage_sources.size() == 1);
    CHECK(c.device_count() == 4);
    CHECK(c.resistors[0].n1 == b->node("a") && c.resistors[0].n2 == b->node("b"));
    CHECK(c.resistors[1].n1 == b->node("b") && c.resistors[1].n2 == kGround);
    CHECK(c.capacitors[0].n1 == b->node("a") && c.capacitors[0].n2 == kGround);
    CHECK(c.voltage_sources[0].n2 == kGround);
    CHECK(c.resistors[0].has_value && c.resistors[0].value == 1000.0);
    CHECK(c.voltage_sources[0].dc == 1.8);
    CHECK(c.resistors[0].name() == "R1");
    CHECK(c.temperature == 25.0);
}

void test_hierarchy() {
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
    CHECK(c.errors == 0);
    // the top level, two `pair` and four `rc`
    CHECK(c.instances.size() == 7);
    CHECK(c.instance_path(kTopInstance).empty());
    CHECK(c.instance_path(1) == "Xp1" && c.instance_path(2) == "Xp1.X1");
    CHECK(c.instances[2].parent == 1 && c.instances[1].parent == kTopInstance);
    CHECK(c.instances[2].def != nullptr && c.instances[2].def->name() == "rc");
    CHECK(c.instances[kTopInstance].def == nullptr);

    // A port is the node of the line; a node inside is one for each instance
    const ResistorDevice* r1 = b->device(c.resistors, "Xp1.X1.R1");
    const ResistorDevice* r2 = b->device(c.resistors, "Xp1.X2.R1");
    const CapacitorDevice* c2 = b->device(c.capacitors, "Xp1.X2.C1");
    CHECK(r1 != nullptr && r2 != nullptr && c2 != nullptr);
    if (r1 == nullptr || r2 == nullptr || c2 == nullptr) return;
    CHECK(r1->n1 == b->node("in") && r1->n2 == b->node("Xp1.X1.mid"));
    CHECK(r2->n1 == b->node("Xp1.n") && r2->n2 == b->node("Xp1.X2.mid"));
    CHECK(c2->n2 == b->node("out"));
    CHECK(b->node("Xp1.X1.mid") != b->node("Xp1.X2.mid"));
    CHECK(b->node("Xp2.n") != kNoId && b->node("Xp2.n") != b->node("Xp1.n"));
    // ground, in, out, out2; n of each pair; mid of each rc
    CHECK(c.nodes.size() == 10);

    // The values use the parameters of the instance; `m` multiplies down
    CHECK(r1->value == 1000.0 && r2->value == 10000.0);
    CHECK(r1->m == 1.0 && r2->m == 3.0);
    const ResistorDevice* deep = b->device(c.resistors, "Xp2.X2.R1");
    CHECK(deep != nullptr && deep->m == 6.0);
    CHECK(deep != nullptr && c.instances[deep->instance].m == 6.0);
}

void test_global_nodes() {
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
    CHECK(in_cell != nullptr && in_own != nullptr && in_gnd != nullptr);
    if (in_cell == nullptr || in_own == nullptr || in_gnd == nullptr) return;
    // a global node is the same node inside a subckt
    CHECK(in_cell->n2 == b->node("vdd") && c.voltage_sources[0].n1 == b->node("vdd"));
    CHECK(b->node("X1.inside") != kNoId);
    // a port of the name of a global node is the port
    CHECK(in_own->n2 == b->node("other"));
    // a port of a name of the ground is the ground, with a warning
    CHECK(in_gnd->n2 == kGround);
    CHECK(c.warnings == 1 && c.errors == 0);
    CHECK(b->has_problem("X3", "is the ground"));
}

void test_mosfets_and_cards() {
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
    CHECK(c.errors == 0);
    CHECK(c.mosfets.size() == 6);
    if (c.mosfets.size() != 6) return;
    const MosfetDevice& m1 = c.mosfets[0];
    CHECK(m1.node_count == 4 && m1.drain() == b->node("d") && m1.gate() == b->node("g"));
    CHECK(m1.source() == kGround && m1.bulk() == kGround);
    CHECK(close_to(m1.l, 0.5e-6) && close_to(m1.w, 1e-6) && m1.nf == 2.0 && m1.m == 4.0);
    CHECK(m1.model != kNoId && c.models[m1.model].name() == "nch.1");
    CHECK(c.models[m1.model].type() == ModelType::Nmos);
    CHECK(close_to(b->param(m1, "NF"), 2.0));
    const Param* vth0 = c.find_param(c.models[m1.model].params, "vth0");
    CHECK(vth0 != nullptr && vth0->value == 0.4);

    // the values by place: L and W, then AD and AS
    const MosfetDevice& m2 = c.mosfets[1];
    CHECK(close_to(m2.l, 2e-6) && c.models[m2.model].name() == "nch.2");
    CHECK(close_to(b->param(m2, "ad"), 3e-12) && close_to(b->param(m2, "as"), 4e-12));
    // three nodes: no bulk
    const MosfetDevice& m3 = c.mosfets[2];
    CHECK(m3.node_count == 3 && m3.bulk() == kNoId && m3.model == m1.model);

    // The card of a subckt: Xa and Xb have the same values (the card does
    // not read `w`), Xc has others
    ModelId a = c.mosfets[3].model, b_card = c.mosfets[4].model, c_card = c.mosfets[5].model;
    CHECK(a != kNoId && a == b_card && a != c_card);
    CHECK(c.models[a].card == c.models[c_card].card);
    CHECK(c.find_param(c.models[c_card].params, "vth0")->value == 0.5);
    // nch.1, nch.2, and two of `loc`
    CHECK(c.models.size() == 4);
}

void test_sources_bound_by_name() {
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
    CHECK(c.controlled_sources.size() == 3 && c.mutual_inductors.size() == 1);
    if (c.controlled_sources.size() != 3 || c.mutual_inductors.size() != 1) return;
    // The F line names the `Vs` of its own level, which comes after it
    const ControlledSourceDevice& f = c.controlled_sources[0];
    CHECK(f.kind == 'F' && f.form == ControlledSourceDevice::Form::Linear);
    CHECK(f.inputs.count == 1 && f.values.count == 1 && c.values[f.values.first] == 2.0);
    std::uint32_t by = c.control_sources[f.inputs.first];
    CHECK(by != kNoId && c.device_path(c.voltage_sources[by]) == "X1.Vs");
    const MutualInductorDevice& k = c.mutual_inductors[0];
    CHECK(k.l1 != kNoId && k.l2 != kNoId && k.coupling == 0.5);
    CHECK(k.l2 != kNoId && c.device_path(c.inductors[k.l2]) == "X1.L2");
    // E: the two nodes that control it
    const ControlledSourceDevice& e = c.controlled_sources[1];
    CHECK(e.inputs.count == 1 && c.control_nodes[e.inputs.first] == b->node("p"));
    CHECK(c.control_nodes[e.inputs.first + 1] == b->node("q"));
    // a source that is not there
    CHECK(c.control_sources[c.controlled_sources[2].inputs.first] == kNoId);
    CHECK(c.errors == 1 && b->has_problem("H1", "no voltage source"));
}

void test_start_at_a_subckt() {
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
    CHECK(b->found && c.errors == 0);
    // only the lines of the subckt, with its default parameters; its
    // ports are nodes
    CHECK(c.resistors.size() == 2 && c.instances.size() == 1);
    CHECK(c.instances[0].def != nullptr);
    CHECK(c.nodes.size() == 4 && b->node("top") != kNoId && b->node("bot") != kNoId);
    CHECK(c.resistors.size() == 2 && c.resistors[0].value == 2000.0);

    options.subckt = "nosuch";
    CHECK(!build(text, options)->found);
}

void test_problems_leave_the_rest() {
    auto b = build(".subckt leaf a b\n"
                   "R1 a b 1\n"
                   ".ends\n"
                   "X1 a b nosuch\n"
                   "X2 a leaf\n"
                   "X3 a b leaf\n"
                   "R1 a b 'undefined_name'\n"
                   "D1 a b nomodel\n");
    const Circuit& c = b->circuit;
    CHECK(c.errors == 4);
    CHECK(b->has_problem("X1", "no definition of subckt"));
    CHECK(b->has_problem("X2", "1 node(s)"));
    CHECK(b->has_problem("R1", "undefined parameter"));
    CHECK(b->has_problem("D1", "no model"));
    // the instance that can be followed, and the devices with a problem
    CHECK(c.instances.size() == 2 && c.resistors.size() == 2 && c.diodes.size() == 1);
    const ResistorDevice* r1 = b->device(c.resistors, "R1");
    CHECK(r1 != nullptr && !r1->has_value);
    CHECK(c.diodes.size() == 1 && c.diodes[0].model == kNoId);
}

void test_device_limit() {
    ElabOptions options;
    options.max_devices = 10;
    auto b = build(".subckt four a\n"
                   "R1 a 0 1\nR2 a 0 1\nR3 a 0 1\nR4 a 0 1\n"
                   ".ends\n"
                   "X1 a four\nX2 a four\nX3 a four\nX4 a four\n",
                   options);
    const Circuit& c = b->circuit;
    CHECK(c.device_count() == 10);
    CHECK(c.errors == 1 && b->has_problem("", "more than 10 devices"));
}

void test_many_problems_are_counted() {
    std::string text = ".subckt bad a\nR1 a 0 nowhere\n.ends\n";
    for (int k = 0; k < 1500; ++k) text += "X" + std::to_string(k) + " n bad\n";
    auto b = build(text);
    CHECK(b->circuit.errors == 1500);
    CHECK(b->circuit.problems.size() == kMaxProblems);
    CHECK(b->circuit.resistors.size() == 1500);
}

// The top cell of a chip can have thousands of ports: no list of ports or
// of nodes has a limit.
void test_many_ports() {
    const int ports = 20000;
    // (eight names on each line, as a netlister writes them)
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
    CHECK(c.errors == 0 && c.warnings == 0);
    CHECK(b->netlist.top.subckts.size() == 1);
    CHECK(b->netlist.top.subckts[0].def->ports.size() == static_cast<std::size_t>(ports));
    // the ground and one node for each port: a port is the node of the X line
    CHECK(c.instances.size() == 2);
    CHECK(c.nodes.size() == static_cast<std::size_t>(ports) + 1);
    const ResistorDevice* r1 = b->device(c.resistors, "X1.R1");
    CHECK(r1 != nullptr);
    if (r1 != nullptr) {
        CHECK(c.node_name(r1->n1) == "n0");
        CHECK(c.node_name(r1->n2) == "n19999");
    }
}

} // namespace

int main() {
    test_flat_circuit();
    test_hierarchy();
    test_global_nodes();
    test_mosfets_and_cards();
    test_sources_bound_by_name();
    test_start_at_a_subckt();
    test_problems_leave_the_rest();
    test_device_limit();
    test_many_problems_are_counted();
    test_many_ports();
    return test_result("elaboration tests");
}
