// The look-ups of a circuit (CircuitIndex): the node, the instance and the device that have a
// full name, and the pins on a node.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "spice/circuit_index.h"
#include "test_kit.h"
#include "text/chars.h"

using namespace spice;

namespace {

using Names = std::vector<std::string>;

Circuit made_of(const Netlist& netlist, const ElabOptions& options) {
    Circuit circuit;
    EXPECT_TRUE(elaborate(netlist, options, circuit));
    return circuit;
}

// A netlist with its circuit and the index of it
struct Indexed : test_kit::Built {
    explicit Indexed(const std::string& path, const ElabOptions& options = ElabOptions())
        : test_kit::Built(path), circuit(made_of(netlist, options)), index(circuit) {}

    const Circuit circuit;
    const CircuitIndex index;

    // What a name finds, as its lines write it; `-` for nothing
    std::string node(const std::string& name) const {
        FlatNode found = 0;
        return index.find_node(name, found) ? circuit.node_name(found) : "-";
    }
    std::string instance(const std::string& path) const {
        Instance found;
        if (!index.find_instance(path, found)) return "-";
        return found.path + " " + std::string(found.cell->def->name());
    }
    std::string device(const std::string& name) const {
        Instance at;
        const Device* found = index.find_device(name, at);
        return found == nullptr ? "-" : at.full_name(found->name());
    }
    // The value of the R line `name`; 0 for none
    double ohms(const std::string& name) const {
        Instance at;
        const Device* found = index.find_device(name, at);
        if (found == nullptr || found->line->kind() != RecordKind::Resistor) return 0;
        return static_cast<const PassiveDevice*>(found)->value;
    }
    // The pins on the node `name`: `X1.R1 0`
    Names pins(const std::string& name) const {
        FlatNode found = 0;
        if (!index.find_node(name, found)) return {"no node"};
        Names all;
        index.for_each_pin(found, [&](const Instance& at, const Device& d, std::size_t pin) {
            EXPECT_EQ(circuit.node(at, d.node(pin)), found);
            all.push_back(at.full_name(d.name()) + " " + std::to_string(pin));
        });
        std::sort(all.begin(), all.end());
        return all;
    }
};

std::unique_ptr<Indexed> build(const std::string& text, const ElabOptions& options = {}) {
    TempFolder folder;
    return std::make_unique<Indexed>(folder.write("deck.sp", "* test\n" + text).string(),
                                     options);
}

std::unique_ptr<Indexed> golden(const std::string& name) {
    return std::make_unique<Indexed>(test_kit::golden_deck(name));
}

// A deck of scripts/hspice_kit/choices
std::unique_ptr<Indexed> choice(const std::string& name) {
    return std::make_unique<Indexed>(
        test_kit::repo("scripts/hspice_kit/choices/" + name + "/deck.sp"));
}

// Two levels, with a `.global` net, a port joined to the ground (X2), two ports on one node (X3)
// and names that hold a `.` or a `\`
const char* const kBlocks = ".global vdd g\\[1\\]\n"
                            ".subckt leaf p q\nR1 p n 1\nR2 n q 1\nR3 n vdd 1\n.ends\n"
                            ".subckt block a b\n"
                            "X1 a m leaf\nX2 0 b leaf\nX3 m m leaf\nR1 a u\\[6\\].b 1\n"
                            ".ends\n"
                            "Xb in OUT block\n"
                            "X\\[0\\] in 0 block\n"
                            "X.1 in d.1 leaf\n"
                            "R1 G[1] vdd 1\n";

} // namespace

TEST(CircuitIndex, ANodeByItsName) {
    const auto b = build(kBlocks);
    const auto expect = [&](const std::string& name, const std::string& node) {
        EXPECT_EQ(b->node(name), node) << name;
    };
    expect("in", "in");
    expect("out", "OUT");
    expect("VDD", "vdd");
    expect("d.1", "d.1");
    for (const char* ground : {"0", "gnd", "GND!", "ground"}) expect(ground, "0");
    // in an instance, and in an instance of it
    expect("xb.m", "Xb.m");
    expect("XB.X1.N", "Xb.X1.n");
    expect("x.1.n", "X.1.n");
    // a `\` before a character that is no letter and no digit is not in the name
    for (const char* name : {"g[1]", "G\\[1\\]"}) expect(name, "g\\[1\\]");
    for (const char* name : {"x[0].x1.n", "X\\[0\\].X1.n", "x\\[0]\\.x1\\.n"}) {
        expect(name, "X\\[0\\].X1.n");
    }
    for (const char* name : {"xb.u[6].b", "Xb.u\\[6\\].b"}) expect(name, "Xb.u\\[6\\].b");
    // a port is the node that it joins
    expect("xb.a", "in");
    expect("xb.x1.p", "in");
    expect("xb.x1.q", "Xb.m");
    expect("xb.x2.p", "0");
    expect("x[0].x2.q", "0");
    expect("xb.x3.p", "Xb.m");
    expect("xb.x3.q", "Xb.m");
    // no node: an instance, a `.global` net or the ground by a path, a name of another level
    for (const char* name : {"xb", "xb.", ".in", "", ".", "xb.x1", "xb.vdd", "xb.0", "xb.gnd", "m",
                             "xb.x1.m", "xb.xb.m", "xc.m", "xb.x1.n.n"}) {
        expect(name, "-");
    }
}

// A name that a line of the level above writes, and that no node of the instance has, is a node
// of the level above (decks `*_from_outside`, `path_connect_*` of scripts/hspice_kit/choices).
TEST(CircuitIndex, ANameFromOutside) {
    auto b = build(".global vdd\n"
                   ".subckt s p gnd\nR1 p gnd 1\nR2 p vdd 1\n.ends\n"
                   "X1 a m s\nR2 x1.gnd x1.vdd 1\nR3 x1.0 x1.zz 1\n");
    EXPECT_EQ(b->node("x1.0"), "m");
    EXPECT_EQ(b->node("X1.GND"), "x1.gnd");
    EXPECT_EQ(b->node("X1.VDD"), "x1.vdd");
    EXPECT_EQ(b->node("X1.ZZ"), "x1.zz");

    // A node has the name that its `.connect` net keeps, a port too.
    b = build("V1 a 0 1\nR1 a n 1k\nR2 k 0 1k\n.connect n k\n");
    EXPECT_EQ(b->node("n"), "n");
    EXPECT_EQ(b->node("k"), "-");
    b = choice("path_connect_body");
    EXPECT_EQ(b->pins("x1.n"), (Names{"r5 0", "x1.r1 1", "x1.r2 0"}));
    EXPECT_EQ(b->pins("x1.k"), (Names{"r3 0", "r4 0"}));
    b = choice("path_connect_port");
    EXPECT_EQ(b->node("x1.n"), "a");
    EXPECT_EQ(b->pins("a"), (Names{"r3 0", "r4 0", "v1 0", "x1.r1 0", "x1.r2 0"}));
    EXPECT_EQ(b->pins("x1.p"), (Names{"r5 0", "r6 0"}));

    // The `\` of a name is not a part of it, also before the `.` of a path.
    b = choice("path_escape_dot");
    EXPECT_EQ(b->pins("x1.n"), (Names{"r2 0", "r3 0", "x1.r1 1", "x1.r4 0"}));

    // The ports of a subckt where the circuit starts are nodes of its own.
    ElabOptions options;
    options.subckt = "block";
    b = build(kBlocks, options);
    EXPECT_EQ(b->node("a"), "a");
    EXPECT_EQ(b->node("x1.p"), "a");
    EXPECT_EQ(b->node("x3.n"), "X3.n");
    EXPECT_EQ(b->node("in"), "-");
}

TEST(CircuitIndex, AnInstanceByItsPath) {
    auto b = build(kBlocks);
    EXPECT_EQ(b->instance("XB"), "Xb block");
    EXPECT_EQ(b->instance("xb.x2"), "Xb.X2 leaf");
    EXPECT_EQ(b->instance("x[0].x3"), "X\\[0\\].X3 leaf");
    EXPECT_EQ(b->instance("x.1"), "X.1 leaf");
    for (const char* path : {"x", "xb.", "xb.x", "xb.x1.r1", "xb.x4", "in", ".", "x1"}) {
        EXPECT_EQ(b->instance(path), "-") << path;
    }
    Instance found;
    ASSERT_TRUE(b->index.find_instance("", found));
    EXPECT_EQ(found.cell, &b->circuit.cells[b->circuit.root_cell]);
    EXPECT_EQ(found.first_node, b->circuit.root().first_node);
    // all that the walk over the instances gives
    b->circuit.for_each_instance([&](const Instance& x) {
        ASSERT_TRUE(b->index.find_instance(x.path, found));
        EXPECT_EQ(found.cell, x.cell);
        EXPECT_EQ(found.path, x.path);
        EXPECT_EQ(found.first_node, x.first_node);
        EXPECT_EQ(found.first_inductor, x.first_inductor);
        EXPECT_EQ(found.ports, x.ports);
        EXPECT_EQ(found.m, x.m);
    });

    // (HSPICE reads a `.` in the name of an X line)
    b = build(".subckt leaf a\nR1 a 0 1\n.ends\n.subckt mid a\nXa a leaf\nXa.b a leaf\n.ends\n"
              "X1 n mid\nX1.Xa m mid\n");
    EXPECT_EQ(b->instance("x1.XA.b"), "X1.Xa.b leaf");
    EXPECT_EQ(b->node("x1.XA.b.a"), "n");
    EXPECT_EQ(b->instance("x1.xa.xa"), "X1.Xa.Xa leaf");
    EXPECT_EQ(b->node("x1.xa.xa.a"), "m");
}

TEST(CircuitIndex, ADeviceByItsName) {
    const auto b = build(std::string(kBlocks) + "C1 in 0 1p\nX9 in OUT not_there w=1u\n"
                                                "V\\#1 vdd 0 1\nJ1 a b c jmod\n");
    EXPECT_EQ(b->device("c1"), "C1");
    EXPECT_EQ(b->device("xb.r1"), "Xb.R1");
    EXPECT_EQ(b->device("XB.X3.r2"), "Xb.X3.R2");
    EXPECT_EQ(b->device("x[0].x1.r3"), "X\\[0\\].X1.R3");
    EXPECT_EQ(b->device("v#1"), "V\\#1");
    EXPECT_EQ(b->device("j1"), "J1");
    EXPECT_EQ(b->device("x9"), "X9"); // a black box
    for (const char* name : {"", "r9", "xb", "xb.x1", "xb.x1.", "xb.r3", "xb.n", "x9.r1"}) {
        EXPECT_EQ(b->device(name), "-") << name;
    }
    // Its place in the list of its kind
    Instance at;
    const Device* r3 = b->index.find_device("xb.x1.r3", at);
    ASSERT_NE(r3, nullptr);
    EXPECT_EQ(r3, &at.cell->resistors[2]);
    EXPECT_EQ(b->circuit.node_name(b->circuit.node(at, r3->node(0))), "Xb.X1.n");
}

// Two instances can have one full name: HSPICE gives it to the one that it makes first, level by
// level (golden `hier_dotted_*`).
TEST(CircuitIndex, AnInstanceThatHoldsADot) {
    auto b = golden("hier_dotted_names");
    EXPECT_EQ(b->ohms("x0.xm.rc"), 3);
    EXPECT_EQ(b->ohms("x0.xm.n.rc"), 3);
    EXPECT_EQ(b->ohms("x0.aaa.rc"), 2);
    EXPECT_EQ(b->ohms("x0.xq.rc"), 2);
    EXPECT_EQ(golden("hier_dotted_collision")->ohms("x0.xq.rc"), 3);
    EXPECT_EQ(golden("hier_dotted_collision_deep")->ohms("x0.xa.xb.xc.rl"), 3);
    b = golden("hier_dotted_collision_order");
    EXPECT_EQ(b->ohms("x0.xa.xb.rc"), 3);
    EXPECT_EQ(b->instance("x0.xa.xb"), "x0.xa.xb cellb");
    b = golden("hier_dotted_collision_order_rev");
    EXPECT_EQ(b->ohms("x0.xa.xb.rc"), 2);
    EXPECT_EQ(b->instance("x0.xa.xb"), "x0.xa.xb cella");
    EXPECT_EQ(golden("hier_dotted_collision_xline_order")->ohms("x0.xa.xb.rc"), 3);
    b = golden("hier_dotted_collision_below");
    EXPECT_EQ(b->ohms("x0.xa.xb.xk.rk"), 5);
    EXPECT_EQ(b->ohms("x0.xa.xb.rc"), 3);
    EXPECT_EQ(b->ohms("x0.xa.xb.xk.rc"), 0);
    // A path that fits 10^16 instances: each cell has an instance `x` and an `x.x`
    std::string text = ".subckt s0 p\nR1 p 0 1\n.ends\n";
    for (int k = 1; k <= 40; ++k) {
        const std::string below = " s" + std::to_string(k - 1) + "\n";
        text += ".subckt s" + std::to_string(k) + " p\nx p" + below + "x.x p" + below + ".ends\n";
    }
    b = build(text + "x p s40\n");
    std::string path = "x";
    for (int k = 0; k < 60; ++k) path += ".x";
    EXPECT_EQ(b->instance(path), path + " s10"); // the one at the highest level
    EXPECT_EQ(b->ohms(path + ".r1"), 0);
    EXPECT_EQ(b->node(path + ".p"), "p");
}

// An element is in the instance with the longest name that the path starts with, or nowhere
// (golden `elem_dotted_*` and `hier_dotted_collision_hidden`, `path_element_dot*` of the kit).
TEST(CircuitIndex, ADeviceThatHoldsADot) {
    EXPECT_EQ(golden("elem_dotted_name_collision")->ohms("x0.ra.rb"), 2);
    EXPECT_EQ(golden("elem_dotted_name_collision_rev")->ohms("x0.ra.rb"), 2);
    auto b = golden("hier_dotted_collision_hidden"); // only the later `x0.xa.xb` has an `rz`
    EXPECT_EQ(b->ohms("x0.xa.xb.rz"), 0);
    EXPECT_EQ(b->ohms("x0.xa.xb.rc"), 3);
    EXPECT_EQ(choice("path_element_dot")->ohms("x1.r.1"), 1e3);
    b = choice("path_element_dot_owner"); // `x1.r` is an instance
    EXPECT_EQ(b->ohms("x1.r.1"), 0);
    EXPECT_EQ(b->ohms("x1.r.r9"), 4e3);
    EXPECT_EQ(choice("path_element_dot_owner_rev")->ohms("x0.ra.rb"), 0);
    EXPECT_EQ(choice("path_element_dot_two")->ohms("x0.ra.rb.rc"), 0); // `x0.ra` is an instance
    EXPECT_EQ(choice("path_element_dot_three")->ohms("x0.ra.rb.rc"), 1e3);
    EXPECT_EQ(choice("path_element_dot_longest")->ohms("x0.ra.rb.rc"), 2e3);
    b = choice("path_element_dot_later");
    EXPECT_EQ(b->ohms("x0.xa.xb.r.b"), 0);
    EXPECT_EQ(b->ohms("x0.xa.xb.rc"), 3e3);
    EXPECT_EQ(build("R.2 a 0 8\n")->ohms("r.2"), 8);
    // a node can be in each of the instances
    b = choice("path_node_two_levels");
    EXPECT_EQ(b->pins("x0.b.c.d"), (Names{"x0.r1 1", "x0.r2 0"}));
    EXPECT_EQ(b->pins("x0.b.c.n"), (Names{"x0.b.c.rc 1"}));
}

TEST(CircuitIndex, ThePinsOfANode) {
    const auto b = build(std::string(kBlocks) +
                         "V1 Xb.X1.n 0 1\n"          // on a node of an instance
                         "X4 Xb.X1.n Xb.m leaf\n"    // so are the ports of an instance
                         "M1 OUT Xb.m 0 0 nch\nE1 OUT 0 Xb.m OUT 2\n.model nch nmos\n"
                         "X9 OUT OUT not_there\nK1 L1 L2 0.5\nL1 in 0 1n\nL2 in 0 1n\n");
    EXPECT_EQ(b->pins("Xb.X1.n"),
              (Names{"V1 0", "X4.R1 0", "Xb.X1.R1 1", "Xb.X1.R2 0", "Xb.X1.R3 0"}));
    EXPECT_EQ(b->pins("Xb.m"), (Names{"E1 2", "M1 1", "X4.R2 1", "Xb.X1.R2 1", "Xb.X3.R1 0",
                                      "Xb.X3.R2 1"}));
    // (each pin of the black box, and the pins of E1 that control it)
    EXPECT_EQ(b->pins("out"), (Names{"E1 0", "E1 3", "M1 0", "X9 0", "X9 1", "Xb.X2.R2 1"}));
    EXPECT_EQ(b->pins("in"), (Names{"L1 0", "L2 0", "X.1.R1 0", "X\\[0\\].R1 0",
                                    "X\\[0\\].X1.R1 0", "Xb.R1 0", "Xb.X1.R1 0"}));
    // The nets that are one at every level, also where a port is joined to them
    EXPECT_EQ(b->pins("0"),
              (Names{"E1 1", "L1 1", "L2 1", "M1 2", "M1 3", "V1 1", "X\\[0\\].X2.R1 0",
                     "X\\[0\\].X2.R2 1", "Xb.X2.R1 0"}));
    EXPECT_EQ(b->pins("vdd"),
              (Names{"R1 1", "X.1.R3 1", "X4.R3 1", "X\\[0\\].X1.R3 1", "X\\[0\\].X2.R3 1",
                     "X\\[0\\].X3.R3 1", "Xb.X1.R3 1", "Xb.X2.R3 1", "Xb.X3.R3 1"}));
    EXPECT_EQ(b->pins("g[1]"), (Names{"R1 0"}));

    // A port that no device uses leads nowhere.
    const auto open = build(".subckt s p q\nR1 p 0 1\n.ends\n.subckt t p q\nX1 q p s\n.ends\n"
                            "X1 a b t\n");
    EXPECT_EQ(open->pins("a"), Names());
    EXPECT_EQ(open->pins("b"), (Names{"X1.X1.R1 0"}));
}

// What is asked of a node costs no more than its pins and the depth: 2^40 instances.
TEST(CircuitIndex, AHugeHierarchy) {
    std::string text = ".global rare\n.subckt s0 a\nR1 a in 1\nR2 in 0 1\n.ends\n"
                       ".subckt last a\nR1 a rare 1\n.ends\n";
    for (int k = 1; k <= 40; ++k) {
        const std::string below = " s" + std::to_string(k - 1) + "\n";
        text += ".subckt s" + std::to_string(k) + " a\nXa a" + below + "Xb b" + below + ".ends\n";
    }
    const auto b = build(text + "X1 top s40\nX2 top last\n");
    std::string path = "X1";
    for (int k = 0; k < 40; ++k) path += k % 2 == 0 ? ".Xb" : ".Xa";
    EXPECT_EQ(b->pins(path + ".in"), (Names{path + ".R1 1", path + ".R2 0"}));
    EXPECT_EQ(b->pins("rare"), (Names{"X2.R1 1"}));
    std::string deepest = "X1";
    for (int k = 0; k < 40; ++k) deepest += ".Xa";
    EXPECT_EQ(b->pins("top"), (Names{deepest + ".R1 0", "X2.R1 0"}));
}

// In each deck of the repository: a name that one node has finds that node, the same for the
// devices, and each node has the pins that a walk over all the instances finds.
TEST(CircuitIndex, TheFlatCircuitOfEveryDeck) {
    std::size_t decks = 0, nodes = 0, devices = 0, pins = 0;
    for (const char* folder : {"golden/cases", "tests/decks", "scripts/hspice_kit"}) {
        const std::string root = test_kit::repo(folder);
        for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
            if (entry.path().extension() != ".sp") continue;
            SCOPED_TRACE(entry.path().string());
            const Indexed b(entry.path().string());
            const Circuit& circuit = b.circuit;

            // The flat circuit
            using Pin = std::tuple<std::string, const Device*, std::size_t>;
            std::vector<std::vector<Pin>> pins_of(circuit.node_count());
            std::vector<std::pair<Instance, const Device*>> all;
            std::map<std::string, int> instances, given; // how often each name is given
            circuit.for_each_instance([&](const Instance& at) {
                ++instances[name_key(at.path)];
                for_each_list(*at.cell, [&](const auto& list) {
                    for (const auto& device : list) {
                        all.emplace_back(at, &device);
                        ++given[name_key(at.full_name(device.name()))];
                        for (std::size_t k = 0; k < device.nodes.size(); ++k) {
                            pins_of[circuit.node(at, device.nodes[k])].emplace_back(at.path,
                                                                                    &device, k);
                        }
                    }
                });
            });
            std::map<std::string, int> node_names;
            for (FlatNode k = 0; k < circuit.node_count(); ++k) {
                ++node_names[name_key(circuit.node_name(k))];
            }

            for (FlatNode k = 0; k < circuit.node_count(); ++k) {
                const std::string name = circuit.node_name(k);
                FlatNode found = 0;
                if (node_names[name_key(name)] == 1) {
                    EXPECT_TRUE(b.index.find_node(name, found) && found == k) << name;
                }
                std::vector<Pin> on_node;
                b.index.for_each_pin(k, [&](const Instance& at, const Device& d, std::size_t pin) {
                    on_node.emplace_back(at.path, &d, pin);
                });
                std::sort(on_node.begin(), on_node.end());
                std::sort(pins_of[k].begin(), pins_of[k].end());
                EXPECT_EQ(on_node, pins_of[k]) << name;
                pins += on_node.size();
            }
            for (const auto& [at, device] : all) {
                const std::string name = at.full_name(device->name());
                if (given[name_key(name)] > 1 || instances[name_key(at.path)] > 1) continue;
                if (device->name().find('.') != std::string::npos) continue; // (can be hidden)
                Instance found;
                EXPECT_EQ(b.index.find_device(name, found), device) << name;
                EXPECT_EQ(found.first_node, at.first_node) << name;
            }
            decks += 1;
            nodes += circuit.node_count();
            devices += all.size();
        }
    }
    EXPECT_GT(decks, 400u);
    EXPECT_GT(nodes, 3000u);
    EXPECT_GT(devices, 4000u);
    EXPECT_GT(pins, 9000u);
}
