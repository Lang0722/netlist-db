// What a deck asks of a simulator, in the Circuit: the voltages of `.ic` and `.nodeset`.
// The rules are those of the decks of scripts/hspice_kit/analyses.
#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "spice/circuit.h"
#include "temp_folder.h"
#include "test_kit.h"
#include "text/number_text.h"

using namespace spice;

namespace {

using std::string;

struct Built : test_kit::Built {
    explicit Built(const string& path) : test_kit::Built(path) {
        elaborate(netlist, ElabOptions(), circuit);
    }
    Circuit circuit;

    // The voltage of each node that has one: `a=1` of an `.ic`, `a~1` of a `.nodeset`
    string voltages() const {
        string out;
        for (const auto& [node, given] : circuit.start_voltages()) {
            if (!out.empty()) out += " ";
            out += circuit.node_name(node) + (given->is_held ? "=" : "~");
            out += plain_text(given->value);
        }
        return out;
    }
    // `error` or `warning`, the path and the message of each problem
    std::vector<string> problems() const {
        std::vector<string> out;
        for (const ElabProblem& p : circuit.problems) {
            out.push_back((p.is_error ? "error " : "warning ") + p.path + ": " + p.message);
        }
        return out;
    }
};

// The circuit of the netlist `text` (a title line is added)
std::unique_ptr<Built> build(const string& text) {
    TempFolder folder;
    return std::make_unique<Built>(folder.write("deck.sp", "* test\n" + text + "\n").string());
}

using Problems = std::vector<string>;

// A subckt with a node inside
const string kCell = ".subckt s p w=1\nr1 p n 1\nr2 n 0 1\n.ends\n";

} // namespace

TEST(StartVoltages, OfTheTopLevel) {
    const auto b = build(".param vdd=1.8\nr1 a b 1\nr2 B c 1\nr3 c d 1\n.ic v(a)=1 V(b)='vdd/2'\n"
                         ".dcvolt c 0.2\n.nodeset d=vdd");
    EXPECT_EQ(b->voltages(), "a=1 b=0.9 c=0.2 d~1.8");
    EXPECT_EQ(b->problems(), Problems());
    const Item<NodeVoltage>& line = *b->circuit.start_voltages()[1].second->line;
    EXPECT_EQ(line.text(line->node), "b");
}

// A line in a body is one for each instance. Two instances that differ only in its value are
// two cells (`ic_body`, `ic_global`).
TEST(StartVoltages, OfASubckt) {
    const auto b = build(".global vdd\n.subckt s p q w=1\nr1 p n 1\nr2 n q 1\n"
                         ".ic v(n)='w*2' v(p)=3 v(vdd)=4\n.ends\nr1 vdd 0 1\n"
                         "x1 a 0 s\nx2 c 0 s w=5\nx3 d 0 s");
    EXPECT_EQ(b->voltages(), "vdd=4 a=3 c=3 d=3 x1.n=2 x2.n=10 x3.n=2");
    EXPECT_EQ(b->circuit.cells.size(), 3u);
    EXPECT_EQ(b->problems(), Problems());
}

// `ic_path`, `ic_path_in_body`, `ic_port_path`
TEST(StartVoltages, OfANodeInAnInstance) {
    const auto b = build(kCell + ".subckt t p\nx9 p s\nx8 p s\n.ic v(x9.n)=0.4\n.ends\n"
                                 "x1 a t\nx2 b t\n.ic v(X1.x8.n)=1 v(x2.x9.p)=2");
    EXPECT_EQ(b->voltages(), "b=2 x1.x9.n=0.4 x1.x8.n=1 x2.x9.n=0.4");
    EXPECT_EQ(b->problems(), Problems());
}

// `ic_named_two`, `ic_named`: the values of a line with `subckt=` are those of the top level.
TEST(StartVoltages, OfEachInstanceOfANamedSubckt) {
    const auto b = build(".param k=0.5 w=7\n" + kCell + "x1 a s\nx2 b s w=2\nr1 n 0 1\n"
                         ".ic v(n)='k*2' v(p)=w subckt=S\n.ic v(n)=5");
    EXPECT_EQ(b->voltages(), "a=7 b=7 n=5 x1.n=1 x2.n=1");
    EXPECT_EQ(b->circuit.cells.size(), 2u);
    EXPECT_EQ(b->problems(), Problems());
}

// Of two voltages for one node, that of the deepest instance counts, then the last one.
TEST(StartVoltages, OneForEachNode) {
    // `ic_twice`; `ic_then_nodeset`, `nodeset_then_ic`
    EXPECT_EQ(build("r1 a 0 1\n.ic v(a)=1 v(a)=2")->voltages(), "a=2");
    EXPECT_EQ(build("r1 a 0 1\n.ic v(a)=1\n.nodeset v(a)=2")->voltages(), "a=1");
    EXPECT_EQ(build("r1 a 0 1\n.nodeset v(a)=2\n.ic v(a)=1")->voltages(), "a=1");
    // `ic_both`, `ic_deep_bodies`: the line of the body, and not the path from above
    const string body = ".subckt s p\nr1 p n 1\nr2 n 0 1\n.ic v(n)=0.2\n.ends\n";
    EXPECT_EQ(build(body + "x1 a s\n.ic v(x1.n)=0.1")->voltages(), "x1.n=0.2");
    // `ic_both_named`, `ic_path_named`: a line with `subckt=` counts after those of the body
    EXPECT_EQ(build(body + "x1 a s\n.ic v(n)=0.3 subckt=s\n.ic v(x1.n)=0.1")->voltages(),
              "x1.n=0.3");
    // `ic_siblings`, `ic_siblings_deep`, `ic_named_deep`
    const string port = ".subckt s p w=1\nr1 p 0 1\n.ic v(p)=w\n.ends\n"
                        ".subckt t q\nr9 q m 1\nx9 m s\nx8 q s w=2\n.ends\n";
    EXPECT_EQ(build(port + "x1 a s w=2\nx2 a s w=3")->voltages(), "a=3");
    EXPECT_EQ(build(port + "x1 a t\nx2 a s w=3")->voltages(), "a=2 x1.m=1");
    EXPECT_EQ(build(port + "x1 a t\n.ic v(m)=4 subckt=t")->voltages(), "a=2 x1.m=1");
}

// Only the lines of the branch that is taken count (`ic_branch`).
TEST(StartVoltages, InABranch) {
    EXPECT_EQ(build("r1 a 0 1\n.if (0)\n.ic v(a)=2\n.else\n.ic v(a)=3\n.endif")->voltages(),
              "a=3");
    EXPECT_EQ(build("r1 a 0 1\n.ic v(a)=1\n.if (1)\n.ic v(a)=2\n.endif\n.ic v(a)=3")->voltages(),
              "a=3");
}

// A line makes no node: HSPICE ignores a voltage of a node that it does not find
// (`ic_unknown`, `ic_connect`), and of the ground (`ic_ground`).
TEST(StartVoltages, OfNoNode) {
    auto b = build("r1 a 0 1\nr2 b 0 1\n.connect a b\n"
                   ".ic v(nosuch)=1 v(a)=2 v(x1.n)=3 v(b)=4\n.nodeset v(gnd)=1");
    EXPECT_EQ(b->voltages(), "a=2");
    EXPECT_EQ(b->circuit.node_count(), 2u);
    EXPECT_EQ(b->problems(),
              (Problems{"warning : `.ic v(nosuch)`: no line of its level uses the node",
                        "warning : `.ic v(x1.n)`: no line of its level uses the node",
                        "warning : `.ic v(b)`: no line of its level uses the node",
                        "warning : `.nodeset v(gnd)`: the ground has no other voltage"}));
    // `ic_named_no_node`, `ic_named_no_instance`, `ic_named_in_body`
    b = build(kCell + ".subckt t p\nx9 p s\n.ic v(n)=0.3 subckt=s\n.ends\nx1 a t\n"
                      ".ic v(zz)=1 subckt=s\n.nodeset v(n)=1 subckt=u");
    EXPECT_EQ(b->voltages(), "");
    EXPECT_EQ(b->problems(),
              (Problems{"warning x1.x9: `.ic v(zz)`: no line of its level uses the node",
                        "warning x1: `.ic v(n)`: HSPICE reads `subckt=` at the top level only",
                        "warning : `.nodeset v(n)`: the circuit has no instance of the subckt "
                        "`u`"}));
}

// `ic_undefined`, `ic_named`
TEST(StartVoltages, AValueThatCannotBeComputed) {
    auto b = build("r1 a 0 1\n.ic v(a)='nosuch*2'");
    EXPECT_EQ(b->voltages(), "");
    ASSERT_EQ(b->circuit.problems.size(), 1u);
    EXPECT_TRUE(b->circuit.problems[0].is_error);
    EXPECT_EQ(b->circuit.problems[0].path, "");
    // (one error, for all the instances)
    b = build(kCell + "x1 a s\nx2 b s w=2\n.ic v(n)=w subckt=s");
    EXPECT_EQ(b->voltages(), "");
    EXPECT_EQ(b->circuit.errors, 1u);
}

// Many lines for the nodes of many instances: the time grows with the deck, not with its square.
TEST(StartVoltages, OfManyInstances) {
    string text = kCell;
    for (int k = 0; k < 20000; ++k) {
        const string n = std::to_string(k);
        text += "x" + n + " a s\n.ic v(x" + n + ".n)=" + n + "\n";
    }
    const auto b = build(text);
    ASSERT_EQ(b->circuit.start_voltages().size(), 20000u);
    EXPECT_EQ(b->circuit.start_voltages()[12345].second->value, 12345);
}
