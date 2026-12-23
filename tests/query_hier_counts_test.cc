// The expanded totals of the summary and the copies and `X` lines of each
// definition: on decks with the counts of HSPICE, on a bare netlist and with
// `top=`, and the notes when a total cannot be given.
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <map>
#include <string>
#include <vector>

#include "query_hier.h"

using namespace query_hier;
using std::string;

TEST(HierCounts, GoldenHierCounts) {
    Net net = load(repo("golden/cases/hier_counts/deck.sp"));
    EXPECT_EQ(copies(net, "blk"), 2u);
    EXPECT_EQ(copies(net, "mid"), 5u);
    EXPECT_EQ(copies(net, "leaf"), 17u);
    EXPECT_EQ(copies(net, "unused"), 0u);
    EXPECT_EQ(row(net, "unused").x_lines, 0u);
    // `leaf` is called by xl1, xl2, xl3 in `mid` and xl0 in `blk`
    EXPECT_EQ(row(net, "leaf").x_lines, 4u);
    EXPECT_EQ(row(net, "mid").x_lines, 3u);
    EXPECT_EQ(row(net, "blk").x_lines, 2u);
    EXPECT_EQ(expanded(net, "resistor"), 48u);
    EXPECT_EQ(expanded(net, "capacitor"), 5u);
    EXPECT_EQ(expanded(net, "mosfet"), 17u);
    EXPECT_EQ(expanded(net, "vsource"), 1u);
    const Summary s = net.summary();
    EXPECT_EQ(expanded_instances(s), 24u);
    EXPECT_EQ(s.expanded_note, "");
    // `m=2` is reported, never multiplied into the copies
    const ElementInfo xm2 = info(net, "x1.xm2");
    EXPECT_TRUE(std::any_of(xm2.params.begin(), xm2.params.end(),
                            [](const NameText& p) { return p.name == "m" && p.text == "2"; }));
    const Paged<InstanceRef> refs = net.instances_of("mid", all_page()).get();
    const auto ref = std::find_if(refs.items.begin(), refs.items.end(),
                                  [](const InstanceRef& r) { return r.instance == "xm2"; });
    ASSERT_NE(ref, refs.items.end());
    EXPECT_EQ(opt(ref->has_m, ref->m), "2");
    EXPECT_EQ(opt(ref->has_copies, ref->copies), 2u) << "two `blk` copies, m not multiplied";
}

TEST(HierCounts, GoldenHierEmptyKinds) {
    // empty subckts, a subckt with only a `.param`, and every element type
    // that HSPICE counts, under an `m=2` instance too
    Net net = load(repo("golden/cases/hier_empty_kinds/deck.sp"));
    const Summary s = net.summary();
    EXPECT_EQ(s.expanded_devices, (std::map<string, std::uint64_t>{{"resistor", 25},
                                                                   {"capacitor", 2},
                                                                   {"inductor", 4},
                                                                   {"k", 2},
                                                                   {"g", 2},
                                                                   {"e", 2},
                                                                   {"f", 2},
                                                                   {"h", 2},
                                                                   {"vsource", 3},
                                                                   {"isource", 2},
                                                                   {"diode", 2}}));
    EXPECT_EQ(copies(net, "empty"), 2u);
    EXPECT_EQ(copies(net, "kinds"), 2u);
    EXPECT_EQ(expanded_instances(s), 6u);
    EXPECT_EQ(s.expanded_note, "");
}

TEST(HierCounts, BareNetlistNoRoot) {
    const string path = repo("tests/decks/asap7_extracted.sp");
    Net net = load(path);
    const std::vector<SubcktRow> all = rows(net);
    EXPECT_EQ(all.size(), 3u);
    for (const SubcktRow& r : all) {
        EXPECT_FALSE(r.has_copies) << r.name;
        EXPECT_EQ(r.copies_note, "no top-level instances");
    }
    // x_lines work without a root
    EXPECT_EQ(row(net, "PM_INVx1_ASAP7_75t_R%A").x_lines, 1u);
    EXPECT_EQ(row(net, "PM_INVx1_ASAP7_75t_R%Y").x_lines, 1u);
    const Summary s = net.summary();
    EXPECT_FALSE(s.has_expanded);
    EXPECT_EQ(s.expanded_note, "no top-level instances");
    // instance paths need a root
    EXPECT_TRUE(net.element_info("m0").failed_with(QueryError::Kind::BadArgument));

    // `top=` the first subckt
    net = load_top(path, "PM_INVx1_ASAP7_75t_R%A");
    EXPECT_EQ(copies(net, "PM_INVx1_ASAP7_75t_R%A"), 1u);
    EXPECT_EQ(copies(net, "PM_INVx1_ASAP7_75t_R%Y"), 0u);
    EXPECT_EQ(copies(net, "INVx1_ASAP7_75t_R"), 0u);
    EXPECT_EQ(expanded(net, "capacitor"), 8u);
    EXPECT_EQ(expanded_instances(net.summary()), 0u);
    EXPECT_EQ(info(net, "c1").def, "PM_INVx1_ASAP7_75t_R%A");
    // `top=` the cell
    net = load_top(path, "invx1_asap7_75t_r");
    EXPECT_EQ(copies(net, "PM_INVx1_ASAP7_75t_R%A"), 1u);
    EXPECT_EQ(copies(net, "PM_INVx1_ASAP7_75t_R%Y"), 1u);
    EXPECT_EQ(expanded(net, "mosfet"), 2u);
    EXPECT_EQ(expanded_instances(net.summary()), 2u);
    const ElementInfo x = info(net, "x_pm_invx1_asap7_75t_r%y");
    EXPECT_EQ(x.binds_to, "PM_INVx1_ASAP7_75t_R%Y");
    Pairs pins;
    for (const PinNet& p : x.pins)
        pins.emplace_back(p.role, p.net);
    EXPECT_EQ(pins, (Pairs{{"vss", "vss"},
                           {"17", "Y"},
                           {"13", "N_M0_d"},
                           {"25", "N_M1_d"},
                           {"11", "N_Y_11"},
                           {"8", "N_Y_8"},
                           {"7", "N_Y_7"}}));
    EXPECT_EQ(info(net, "x_pm_invx1_asap7_75t_r%y.r1").def, "PM_INVx1_ASAP7_75t_R%Y");
}

TEST(HierCounts, EncryptedBlockNotedInTotals) {
    // the elements of a `.prot freelib` block are not read, so the totals
    // miss them: the note says so
    TempFolder folder;
    Net net = load_text(folder, "prot",
                        "* t\n.subckt cell a\nr1 a 0 1\n.prot freelib\nr2 a 0 2\n.unprot\n.ends\n"
                        "x1 1 cell\n");
    EXPECT_EQ(with_code(net, "encrypted_block").size(), 1u);
    EXPECT_EQ(expanded(net, "resistor"), 1u);
    const string note = net.summary().expanded_note;
    EXPECT_TRUE(contains(note, "encrypted_block")) << note;
}

TEST(HierCounts, OverflowNote) {
    // l0 calls l1 twice, l1 calls l2 twice, ...: l64 has 2^64 copies
    string text = "* t\n";
    for (int k = 0; k < 64; ++k) {
        const string n = std::to_string(k + 1);
        text += ".subckt l" + std::to_string(k) + " p\nxa p l" + n + "\nxb p l" + n + "\n.ends\n";
    }
    text += ".subckt l64 p\nr1 p 0 1\n.ends\nx0 1 l0\n";
    TempFolder folder;
    Net net = load_text(folder, "overflow", text);
    EXPECT_EQ(copies(net, "l63"), std::uint64_t{1} << 63);
    const SubcktRow r = row(net, "l64");
    EXPECT_FALSE(r.has_copies);
    EXPECT_EQ(r.copies_note, "overflow");
    const Summary s = net.summary();
    EXPECT_FALSE(s.has_expanded);
    EXPECT_TRUE(contains(s.expanded_note, "overflow")) << s.expanded_note;
    EXPECT_TRUE(with_code(net, "subckt_cycle").empty());
}

TEST(HierCounts, DeepAndWideHierarchiesAreLinear) {
    // a chain of 20k definitions (no recursion in the analysis) and a
    // definition with 20k X lines
    const int n = 20000;
    const string last = "c" + std::to_string(n);
    string text = "* t\n";
    for (int k = 0; k < n; ++k) {
        text += ".subckt c" + std::to_string(k) + " p\nxn p c" + std::to_string(k + 1) +
                "\nr1 p 0 1\n.ends\n";
    }
    text += ".subckt " + last + " p\nr1 p 0 1\n.ends\n.subckt wide p\n";
    for (int k = 0; k < n; ++k)
        text += "x" + std::to_string(k) + " p " + last + "\n";
    text += ".ends\nx0 1 c0\nxw 1 wide\n";
    TempFolder folder;
    const auto start = std::chrono::steady_clock::now();
    Net net = load_text(folder, "deep_wide", text);
    const auto took = std::chrono::steady_clock::now() - start;
    // the walk goes no deeper than 256 levels of instances: the copies of
    // the end of the chain are not known
    EXPECT_FALSE(copies(net, last));
    EXPECT_EQ(with_code(net, "hierarchy_too_deep").size(), 1u);
    EXPECT_EQ(copies(net, "wide"), 1u);
    EXPECT_EQ(info(net, "x0" + repeated(".xn", 250) + ".r1").def, "c250");
    EXPECT_LT(took, std::chrono::seconds(20));
}
