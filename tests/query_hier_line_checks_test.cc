// The checks of element and `X` lines on instance paths that HSPICE rejects:
// `m` <= 0, two lines with one name, and a node count that is not the port
// count; Warnings only in definitions that no instance path reaches.
#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <tuple>
#include <vector>

#include "query_hier.h"

using namespace query_hier;
using std::string;
using Lines = std::vector<std::uint32_t>;
using LevelLines = std::vector<std::pair<string, std::uint32_t>>;

namespace {

string deck_of(const string& name) { return repo("golden/cases/" + name + "/deck.sp"); }

string rejected_of(const string& name) {
    return string_of(expected(name)["extra"]["rejected"]);
}

bool all_level(const std::vector<DiagnosticRow>& diags, const string& level) {
    return std::all_of(diags.begin(), diags.end(),
                       [&](const DiagnosticRow& d) { return d.level == level; });
}

bool all_say(const std::vector<DiagnosticRow>& diags, const string& part) {
    return std::all_of(diags.begin(), diags.end(),
                       [&](const DiagnosticRow& d) { return contains(d.message, part); });
}

const InstanceRef* line_named(const std::vector<InstanceRef>& refs, const string& instance) {
    for (const InstanceRef& r : refs) {
        if (r.instance == instance) return &r;
    }
    return nullptr;
}

} // namespace

TEST(HierLineChecks, GoldenMNotPositive) {
    // HSPICE rejects an element or `X` line with `m` <= 0 on an instance
    // path: "Multiplication factor(M) for the element x1.x1 cannot be < or
    // = zero"
    for (const auto& [name, lines] : std::vector<std::pair<string, Lines>>{
             {"hier_m_zero", {6, 9}},
             {"hier_m_negative", {6}},
             {"elem_m_zero", {3, 8}},
             {"elem_m_negative", {3, 8}},
         }) {
        const string rejected = rejected_of(name);
        EXPECT_TRUE(contains(rejected, "Multiplication factor(M)")) << name << ": " << rejected;
        Net net = load(deck_of(name));
        const std::vector<DiagnosticRow> ms = with_code(net, "m_not_positive");
        EXPECT_EQ(lines_of(ms), lines) << name << ": " << shown(ms);
        EXPECT_TRUE(all_level(ms, "error")) << name;
        EXPECT_TRUE(all_say(ms, "HSPICE rejects")) << name << ": " << shown(ms);
        const Summary s = net.summary();
        EXPECT_EQ(s.errors, lines.size()) << name << ": " << shown(all_diags(net));
        EXPECT_TRUE(contains(s.expanded_note, "m_not_positive")) << name << ": " << s.expanded_note;
    }
    Net net = load(deck_of("hier_m_zero"));
    const std::vector<InstanceRef> refs = net.instances_of("cell", all_page()).get().items;
    const InstanceRef* x1 = line_named(refs, "x1");
    ASSERT_NE(x1, nullptr);
    EXPECT_EQ(opt(x1->has_m, x1->m), "0");
    EXPECT_TRUE(any_holds(x1->caveats, "m_not_positive")) << joined(x1->caveats);
    const InstanceRef* x2 = line_named(refs, "x2");
    ASSERT_NE(x2, nullptr);
    EXPECT_TRUE(x2->caveats.empty()) << joined(x2->caveats);
    const std::vector<string> rc = info(net, "x1.rc").caveats;
    EXPECT_TRUE(any_holds(rc, "`x1` has `m=0`")) << joined(rc);
    // the sign stays in the message
    net = load(deck_of("elem_m_negative"));
    const std::vector<DiagnosticRow> ms = with_code(net, "m_not_positive");
    ASSERT_GE(ms.size(), 2u);
    EXPECT_TRUE(contains(ms[0].message, "`m=-0.5`")) << ms[0].message;
    EXPECT_TRUE(contains(ms[1].message, "`m=-1`")) << ms[1].message;
}

TEST(HierLineChecks, GoldenElemMZeroUnused) {
    // `m=0` on lines of a subckt with no instances: HSPICE runs the deck,
    // so the loader gives Warnings only
    TempFolder folder;
    Net net = load(deck_of("elem_m_zero_unused"));
    const Summary s = net.summary();
    EXPECT_EQ(s.errors, 0u) << shown(all_diags(net));
    const std::vector<DiagnosticRow> ms = with_code(net, "m_not_positive");
    EXPECT_EQ(levels_and_lines(ms), (LevelLines{{"warning", 6}, {"warning", 7}}));
    ASSERT_FALSE(ms.empty());
    EXPECT_TRUE(contains(ms[0].message, "HSPICE does not check it")) << ms[0].message;
    EXPECT_EQ(expanded(net, "resistor"),
              expected("elem_m_zero_unused")["totals"]["resistors"].natural());
    EXPECT_EQ(s.expanded_note, "");
    // the value of an expression counts (golden `m_expr_zero`)
    net = load_text(folder, "m_values",
                    "* t\n.param mz=0\n.subckt c a\nr1 a 0 1 m=2\n.ends\nx1 1 c m=mz\n"
                    "x2 1 c m=0.5\nr2 1 0 1 m='1-1'\nr3 1 0 1 m='1+mz'\n");
    EXPECT_EQ(lines_of(with_code(net, "m_not_positive")), (Lines{6, 8}));
    // and so it does for the answers about the lines
    for (const string path : {"x1.r1", "x1"}) {
        const std::vector<string> caveats = info(net, path).caveats;
        EXPECT_TRUE(any_holds(caveats, "`x1` has `m=0`")) << path << ": " << joined(caveats);
    }
    EXPECT_TRUE(any_holds(info(net, "r2").caveats, "`r2` has `m=0`"));
    EXPECT_FALSE(any_holds(info(net, "r3").caveats, "m_not_positive"));
    EXPECT_FALSE(any_holds(info(net, "x2.r1").caveats, "m_not_positive"));
    const std::vector<InstanceRef> refs = net.instances_of("c", all_page()).get().items;
    ASSERT_NE(line_named(refs, "x1"), nullptr);
    EXPECT_TRUE(any_holds(line_named(refs, "x1")->caveats, "m_not_positive"));
    EXPECT_FALSE(any_holds(line_named(refs, "x2")->caveats, "m_not_positive"));
    // a number in quotes, with a sign, is checked
    net = load_text(folder, "m_quoted",
                    "* t\n.subckt c a\nr1 a 0 1\n.ends\nx1 1 c m='0'\nc1 1 0 1p m=+0\n");
    EXPECT_EQ(lines_of(with_code(net, "m_not_positive")), (Lines{5, 6}));
}

// One name in two branches of one `.if` block is no duplicate: an instance
// reads one branch. HSPICE runs such a macro (golden/NOTES.md, the `.if`
// macro that has `M0` in each branch). A name in a branch and outside the
// block is one in the instances that read the branch.
TEST(HierLineChecks, DuplicateInIfBranches) {
    TempFolder folder;
    Net net = load_text(folder, "dup_if",
                        "* t\n.model n nmos level=54\n.subckt mac d g s b ll=1u\n.if (ll<4u)\n"
                        "M0 d g s b n l=ll w=1u\n.else\nM0 d g s b n l='ll*2' w=1u\n.endif\n"
                        ".ends\nX0 d g s 0 mac ll=5u\nV1 d 0 1\n.end\n");
    EXPECT_EQ(net.summary().errors, 0u) << shown(all_diags(net));
    EXPECT_TRUE(with_code(net, "duplicate_element").empty());
    const std::vector<string> m0 = info(net, "x0.m0").caveats;
    EXPECT_FALSE(any_holds(m0, "HSPICE rejects")) << joined(m0);
    const string outside = "* t\n.model n nmos level=54\n.subckt mac d g s b ll=1u\n"
                           "M0 d g s b n l=ll w=1u\n.if (ll<4u)\nM0 d g s b n l=ll w=1u\n"
                           ".endif\n.ends\nX0 d g s 0 mac ll=5u\n";
    net = load_text(folder, "dup_if_outside", outside);
    EXPECT_TRUE(problems(net).empty()) << shown(problems(net));
    net = load_text(folder, "dup_if_outside_read", outside + "X1 d g s 0 mac\n");
    const std::vector<DiagnosticRow> ds = problems(net);
    ASSERT_EQ(ds.size(), 1u) << shown(ds);
    EXPECT_EQ(ds[0].level, "error");
    EXPECT_EQ(ds[0].code, "duplicate_element");
    EXPECT_EQ(ds[0].message, "`M0` in subckt `mac`: line 4 has this name already, which HSPICE "
                             "rejects (in 1 of the 2 instances of `mac`, first at `X1.M0`). "
                             "Line: `M0 d g s b n l=ll w=1u`");
    // so do the answers about a path
    EXPECT_TRUE(info(net, "x0.m0").caveats.empty()) << joined(info(net, "x0.m0").caveats);
    EXPECT_TRUE(any_holds(info(net, "x1.m0").caveats, "duplicate_element"));
}

TEST(HierLineChecks, GoldenDuplicateElement) {
    // two element or `X` lines with one name in one definition on an
    // instance path: HSPICE rejects the deck ("attempts to redefine")
    for (const auto& [name, lines] : std::vector<std::pair<string, Lines>>{
             {"hier_dup_instance", {11, 17}},
             {"hier_dup_instance_sub", {11}},
             {"elem_dup_name", {4}},
             {"elem_dup_name_sub", {4}},
         }) {
        const string rejected = rejected_of(name);
        EXPECT_TRUE(contains(rejected, "attempts to redefine")) << name << ": " << rejected;
        Net net = load(deck_of(name));
        const std::vector<DiagnosticRow> ds = with_code(net, "duplicate_element");
        EXPECT_EQ(lines_of(ds), lines) << name << ": " << shown(ds);
        EXPECT_TRUE(all_level(ds, "error")) << name;
        EXPECT_TRUE(all_say(ds, "HSPICE rejects")) << name << ": " << shown(ds);
        const Summary s = net.summary();
        EXPECT_EQ(s.errors, lines.size()) << name << ": " << shown(all_diags(net));
        EXPECT_TRUE(contains(s.expanded_note, "duplicate_element"))
            << name << ": " << s.expanded_note;
    }
    // the first line is used, with a caveat
    Net net = load(deck_of("hier_dup_instance"));
    const ElementInfo x1 = info(net, "x1");
    EXPECT_EQ(x1.binds_to, "wrap");
    EXPECT_TRUE(any_holds(x1.caveats, "duplicate_element")) << joined(x1.caveats);
    const ElementInfo rc = info(net, "x1.xq.rc");
    EXPECT_EQ(rc.def, "cell");
    // `x1` and `xq` both name two lines: one caveat, with the count (one
    // caveat for each kind)
    std::vector<string> dup_caveats;
    for (const string& c : rc.caveats) {
        if (contains(c, "duplicate_element")) dup_caveats.push_back(c);
    }
    ASSERT_EQ(dup_caveats.size(), 1u) << joined(rc.caveats);
    EXPECT_TRUE(contains(dup_caveats[0], "1 more name")) << dup_caveats[0];
    EXPECT_TRUE(info(net, "rt1").caveats.empty());
    const std::vector<DiagnosticRow> ds = with_code(net, "duplicate_element");
    ASSERT_EQ(ds.size(), 2u);
    EXPECT_TRUE(contains(ds[1].message, "line 15 has this name")) << ds[1].message;
    // `instances_of` and `subckt_info` say so too: `wrap` has two `xq` (the
    // second calls `cell3`), and the top level two `x1`
    const std::vector<InstanceRef> refs = net.instances_of("cell3", all_page()).get().items;
    std::vector<std::tuple<string, string, std::uint32_t>> at;
    for (const InstanceRef& r : refs) {
        at.emplace_back(r.parent, r.instance, r.loc.line);
        EXPECT_TRUE(any_holds(r.caveats, "duplicate_element")) << r.instance;
    }
    EXPECT_EQ(at, (std::vector<std::tuple<string, string, std::uint32_t>>{{"(top level)", "x1", 17},
                                                                          {"wrap", "xq", 11}}));
    const SubcktInfo wrap = net.subckt_info("wrap").get();
    EXPECT_TRUE(any_holds(wrap.caveats, "duplicate_element")) << joined(wrap.caveats);
    const SubcktInfo cell = net.subckt_info("cell").get();
    EXPECT_TRUE(cell.caveats.empty()) << joined(cell.caveats);
}

TEST(HierLineChecks, GoldenDuplicateElementUnused) {
    // the same lines in a subckt with no instances: HSPICE runs the deck,
    // so the loader gives Warnings only
    for (const string name : {"hier_dup_instance_unused", "elem_dup_name_unused"}) {
        Net net = load(deck_of(name));
        const Summary s = net.summary();
        EXPECT_EQ(s.errors, 0u) << name << ": " << shown(all_diags(net));
        const std::vector<DiagnosticRow> ds = with_code(net, "duplicate_element");
        EXPECT_EQ(levels_and_lines(ds), (LevelLines{{"warning", 7}})) << name;
        ASSERT_FALSE(ds.empty()) << name;
        EXPECT_TRUE(contains(ds[0].message, "no instance path reaches it, so HSPICE does not "
                                            "check it"))
            << ds[0].message;
        EXPECT_EQ(s.expanded_note, "") << name;
        EXPECT_EQ(expanded(net, "resistor"), expected(name)["totals"]["resistors"].natural());
    }
}

TEST(HierLineChecks, GoldenPortCountMismatch) {
    // an `X` line whose node count is not the port count of its subckt:
    // HSPICE rejects the deck on an instance path ("Number of nodes
    // mismatch between instance "x1" and subcircuit "cell"")
    for (const auto& [name, line, path] : std::vector<std::tuple<string, std::uint32_t, string>>{
             {"hier_port_more", 6, "x1.rc"},
             {"hier_port_fewer", 7, "x1.xc.rc"},
             // one `X` line, two bindings (dynamic lookup): only
             // `outer2>only` (3 ports) under `x2` mismatches
             {"hier_port_dynamic", 3, "x2.xt.xn.ro"},
             // `params:` is a port: `cell a b params: w=1` has 3
             {"hier_port_params_colon", 17, "x1.rc"},
         }) {
        const string rejected = rejected_of(name);
        EXPECT_TRUE(
            contains(rejected, "(deck.sp:" + std::to_string(line) + ") Number of nodes mismatch"))
            << name << ": " << rejected;
        Net net = load(deck_of(name));
        const std::vector<DiagnosticRow> ds = with_code(net, "port_count_mismatch");
        EXPECT_EQ(levels_and_lines(ds), (LevelLines{{"error", line}})) << name << ": " << shown(ds);
        ASSERT_FALSE(ds.empty()) << name;
        EXPECT_TRUE(contains(ds[0].message, "HSPICE rejects")) << ds[0].message;
        const string callee = name == "hier_port_dynamic" ? "outer2>only" : "cell";
        for (const InstanceRef& r : net.instances_of(callee, all_page()).get().items) {
            EXPECT_EQ(any_holds(r.caveats, "port_count_mismatch"), r.loc.line == line)
                << name << ": " << r.instance << ": " << joined(r.caveats);
        }
        if (name == "hier_port_dynamic") {
            EXPECT_TRUE(contains(ds[0].message, "`outer2>only`")) << ds[0].message;
            EXPECT_FALSE(any_holds(info(net, "x1.xt.xn.ro").caveats, "port_count_mismatch"))
                << "x1's binding has 2 ports";
        }
        const Summary s = net.summary();
        EXPECT_EQ(s.errors, 1u) << name << ": " << shown(all_diags(net));
        EXPECT_TRUE(contains(s.expanded_note, "port_count_mismatch"))
            << name << ": " << s.expanded_note;
        // the line makes no instance (hier/instance.h): the paths below it
        // stop, with the reason
        const Reply<ElementInfo> below = net.element_info(path);
        EXPECT_TRUE(below.failed_with(QueryError::Kind::BadArgument)) << name;
        EXPECT_TRUE(contains(below.error.message, "port_count_mismatch"))
            << name << ": " << below.error.message;
    }
    // in a subckt that no instance path reaches, HSPICE runs the deck with
    // no warning (`hier_port_unused`): a Warning for each line
    Net net = load(deck_of("hier_port_unused"));
    const std::vector<DiagnosticRow> ds = with_code(net, "port_count_mismatch");
    EXPECT_EQ(levels_and_lines(ds), (LevelLines{{"warning", 6}, {"warning", 7}})) << shown(ds);
    const Summary s = net.summary();
    EXPECT_EQ(s.errors, 0u) << shown(all_diags(net));
    EXPECT_EQ(s.expanded_note, "");
    EXPECT_EQ(expanded(net, "resistor"),
              expected("hier_port_unused")["totals"]["resistors"].natural());
}

TEST(HierLineChecks, GoldenHierPortForms) {
    // node counts equal to the port counts in other written forms: HSPICE
    // runs the deck. `params:` in a `.subckt` header is a port: `cell a b
    // params: w=1` has 3 ports (with 2 nodes, `hier_port_params_colon` is
    // rejected)
    Net net = load(deck_of("hier_port_forms"));
    EXPECT_TRUE(problems(net).empty()) << shown(problems(net));
    EXPECT_TRUE(with_code(net, "port_count_mismatch").empty());
    const SubcktInfo cell = net.subckt_info("cell").get();
    ASSERT_EQ(cell.ports.size(), 3u) << joined(cell.ports);
    EXPECT_EQ(lower(cell.ports[2]), "params:");
    EXPECT_EQ(net.subckt_info("cell3").get().ports.size(), 3u);
    EXPECT_EQ(info(net, "x4").pins.size(), 3u);
    EXPECT_EQ(info(net, "x5.rm").def, "mac");
}
