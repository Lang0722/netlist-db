// Call cycles and re-entry (a definition instantiated inside an instance of
// itself): an Error on an instance path, as HSPICE rejects the deck, and a
// Warning in definitions that no instance path reaches.
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "query_hier.h"

using namespace query_hier;
using std::string;

TEST(HierCycles, CycleReported) {
    TempFolder folder;
    Net net = load_text(folder, "cycle",
                        "* t\n"
                        ".subckt a p\n"
                        "xb p b\n"
                        ".ends\n"
                        ".subckt b p\n"
                        "xa p a\n"
                        "xl p leaf\n"
                        ".ends\n"
                        ".subckt leaf p\n"
                        "r1 p 0 1\n"
                        ".ends\n"
                        ".subckt fine p\n"
                        "r1 p 0 1\n"
                        ".ends\n"
                        "x1 1 a\n"
                        "x2 1 fine\n");
    const std::vector<DiagnosticRow> cycles = with_code(net, "subckt_cycle");
    ASSERT_EQ(cycles.size(), 1u) << shown(all_diags(net));
    EXPECT_EQ(cycles[0].level, "error");
    EXPECT_TRUE(contains(cycles[0].message, "`a`") && contains(cycles[0].message, "`b`"))
        << cycles[0].message;
    EXPECT_TRUE(contains(cycles[0].message, "HSPICE rejects")) << cycles[0].message;
    EXPECT_TRUE(cycles[0].has_loc);
    for (const char* def : {"a", "b", "leaf"}) {
        const SubcktRow r = row(net, def);
        EXPECT_FALSE(r.has_copies) << def;
        EXPECT_TRUE(contains(r.copies_note, "cycle")) << def << ": " << r.copies_note;
    }
    EXPECT_EQ(copies(net, "fine"), 1u);
    const Summary s = net.summary();
    EXPECT_FALSE(s.has_expanded);
    EXPECT_TRUE(contains(s.expanded_note, "cycle")) << s.expanded_note;
    // a self call
    net = load_text(folder, "self_cycle", "* t\n.subckt s p\nxs p s\n.ends\nx1 1 s\n");
    EXPECT_EQ(with_code(net, "subckt_cycle").size(), 1u);
    EXPECT_FALSE(copies(net, "s"));
}

TEST(HierCycles, UnusedCycleHasNoCopies) {
    // a cycle that no instance reaches: reported as a Warning (HSPICE runs
    // such a deck: golden `hier_unused_cycle_unres`), and nothing expands
    TempFolder folder;
    Net net = load_text(folder, "unused_cycle",
                        "* t\n.subckt a p\nxb p b\n.ends\n.subckt b p\nxa p a\n.ends\nr1 1 0 1\n");
    const std::vector<DiagnosticRow> cycles = with_code(net, "subckt_cycle");
    ASSERT_EQ(cycles.size(), 1u);
    EXPECT_EQ(cycles[0].level, "warning");
    EXPECT_EQ(net.summary().errors, 0u);
    EXPECT_EQ(copies(net, "a"), 0u);
    EXPECT_EQ(copies(net, "b"), 0u);
    EXPECT_EQ(expanded(net, "resistor"), 1u);
}

TEST(HierCycles, GoldenHierUnusedCycleUnres) {
    // HSPICE runs the deck with no warning: an unused `loop` that calls
    // itself, and an unused `orphan` that calls an undefined name
    Net net = load(repo("golden/cases/hier_unused_cycle_unres/deck.sp"));
    const Summary s = net.summary();
    EXPECT_EQ(s.errors, 0u) << shown(all_diags(net));
    const std::vector<DiagnosticRow> cycles = with_code(net, "subckt_cycle");
    ASSERT_EQ(cycles.size(), 1u);
    EXPECT_EQ(cycles[0].level, "warning");
    EXPECT_TRUE(contains(cycles[0].message, "HSPICE does not check it")) << cycles[0].message;
    const std::vector<DiagnosticRow> unres = with_code(net, "unresolved_subckt");
    ASSERT_EQ(unres.size(), 1u);
    EXPECT_EQ(unres[0].level, "warning");
    EXPECT_TRUE(contains(unres[0].message, "`xq`") && contains(unres[0].message, "`nosuch`"))
        << unres[0].message;
    EXPECT_EQ(copies(net, "loop"), 0u);
    EXPECT_EQ(copies(net, "orphan"), 0u);
    EXPECT_EQ(copies(net, "used"), 1u);
    EXPECT_EQ(expanded(net, "resistor"), 1u);
    EXPECT_EQ(expanded_instances(s), 1u);
    EXPECT_EQ(s.expanded_note, "");
}

TEST(HierCycles, GoldenHierReentry) {
    // HSPICE rejects a definition instantiated inside an instance of itself,
    // also when the inner instance binds its `X` lines elsewhere so that the
    // expansion ends: `aa` -> `bb` -> `aa` -> `bb>bb` (`aa` nests `zz`,
    // which no line calls), and the same with `a` and `s`
    for (const auto& [name, def] : std::vector<std::pair<string, string>>{
             {"hier_reentry", "aa"}, {"hier_reentry_unscoped", "a"}}) {
        const string rejected = string_of(expected(name)["extra"]["rejected"]);
        EXPECT_TRUE(contains(rejected, "defined recursively")) << rejected;
        Net net = load(repo("golden/cases/" + name + "/deck.sp"));
        const std::vector<DiagnosticRow> cycles = with_code(net, "subckt_cycle");
        ASSERT_EQ(cycles.size(), 1u) << name << ": " << shown(all_diags(net));
        EXPECT_EQ(cycles[0].level, "error");
        EXPECT_TRUE(
            contains(cycles[0].message, "calls subckt `" + def + "`, inside an instance of it"))
            << cycles[0].message;
        EXPECT_FALSE(copies(net, def)) << name;
        EXPECT_TRUE(contains(row(net, def).copies_note, "subckt_cycle")) << name;
        const Summary s = net.summary();
        EXPECT_GE(s.errors, 1u) << name;
        EXPECT_FALSE(s.has_expanded) << name;
        EXPECT_TRUE(contains(s.expanded_note, "subckt_cycle")) << name << ": " << s.expanded_note;
    }
    Net net = load(repo("golden/cases/hier_reentry/deck.sp"));
    const std::vector<DiagnosticRow> cycles = with_code(net, "subckt_cycle");
    ASSERT_FALSE(cycles.empty());
    EXPECT_TRUE(starts_with(cycles[0].message, "`xa` in subckt `bb`: it calls subckt `aa`"))
        << cycles[0].message;
    EXPECT_TRUE(contains(cycles[0].message, "first at `x1.xb.xa`")) << cycles[0].message;
    EXPECT_TRUE(cycles[0].has_loc);
    EXPECT_EQ(cycles[0].loc.line, 14u);
    // the definitions in and below the cycle have no number; the walk does
    // not go into the inner `aa`, so no instance path reaches `bb>bb`
    EXPECT_FALSE(copies(net, "bb"));
    EXPECT_EQ(copies(net, "bb>bb"), 0u);
    EXPECT_EQ(copies(net, "aa>zz"), 0u);
    // the paths stop at the line that re-enters, with the reason (design.md
    // decision "Hierarchy")
    const Reply<ElementInfo> deep = net.element_info("x1.xb.xa.xb.rn");
    ASSERT_TRUE(deep.failed_with(QueryError::Kind::BadArgument)) << deep.error.message;
    EXPECT_TRUE(contains(deep.error.message, "inside an instance of it")) << deep.error.message;
    EXPECT_TRUE(contains(deep.error.message, "subckt_cycle")) << deep.error.message;
    // the instance line itself is in `aa`
    EXPECT_EQ(info(net, "x1.xb").def, "aa");
}

TEST(HierCycles, ReentryInUnusedDefinitionIsAWarning) {
    // `a` -> `s` -> `a` -> `s>s` in a definition with no instances
    TempFolder folder;
    Net net = load_text(folder, "reentry_unused",
                        "* t\n"
                        ".subckt a p\nxs p s\n.ends\n"
                        ".subckt s p\n.subckt s p\nr1 p 0 1\n.ends\nxa p a\n.ends\n"
                        ".subckt fine p\nr1 p 0 1\n.ends\n"
                        "x1 1 fine\n");
    const std::vector<DiagnosticRow> cycles = with_code(net, "subckt_cycle");
    ASSERT_EQ(cycles.size(), 1u) << shown(all_diags(net));
    EXPECT_EQ(cycles[0].level, "warning");
    EXPECT_EQ(copies(net, "a"), 0u);
    EXPECT_EQ(expanded(net, "resistor"), 1u);
    EXPECT_EQ(net.summary().errors, 0u);
}

TEST(HierCycles, ImaginedCycleThroughAReachedDefinitionIsAWarning) {
    // the used `a` calls `b` (the top-level one on its instance path). The
    // unused `spare` nests a `b` that calls `a`, and calls `a`: in the
    // imagined instance of `spare`, `a` binds `b` to `spare>b`, a cycle.
    // HSPICE does not check it (no instance path reaches `spare`): a
    // Warning, and the answers about `a` keep its instance paths
    TempFolder folder;
    Net net = load_text(folder, "imagined_cycle",
                        "* t\n"
                        ".subckt a p\nxb p b\n.ends\n"
                        ".subckt b p\nr1 p 0 1\n.ends\n"
                        ".subckt spare p\n.subckt b p\nxa p a\n.ends\nxs p a\n.ends\n"
                        "x1 1 a\n");
    EXPECT_EQ(net.summary().errors, 0u) << shown(all_diags(net));
    const std::vector<DiagnosticRow> cycles = with_code(net, "subckt_cycle");
    ASSERT_EQ(cycles.size(), 1u) << shown(cycles);
    EXPECT_EQ(cycles[0].level, "warning");
    EXPECT_TRUE(starts_with(cycles[0].message,
                            "`xa` in subckt `spare>b`: it calls subckt `a`, inside an instance "
                            "of it"))
        << cycles[0].message;
    const SubcktInfo a = net.subckt_info("a", all_page()).get();
    ASSERT_FALSE(a.children.empty());
    EXPECT_EQ(a.children[0].binds_to, std::vector<string>{"b"});
    EXPECT_EQ(copies(net, "a"), 1u);
    EXPECT_EQ(copies(net, "b"), 1u);
    // `x1`, and `xs` in `spare` and `xa` in `spare>b` (no instances)
    EXPECT_EQ(row(net, "a").x_lines, 3u);
    EXPECT_EQ(expanded(net, "resistor"), 1u);
}

TEST(HierCycles, GoldenHierUnusedNested) {
    // a used `outer` nests an unused `helper` that calls an undefined name,
    // or an unused `loop` that calls itself: HSPICE runs both decks with no
    // warning. The loader checks the nested definition inside an imagined
    // instance of `outer` and gives a Warning
    Net net = load(repo("golden/cases/hier_unused_nested_unres/deck.sp"));
    EXPECT_EQ(net.summary().errors, 0u) << shown(all_diags(net));
    const std::vector<DiagnosticRow> unres = with_code(net, "unresolved_subckt");
    ASSERT_EQ(unres.size(), 1u) << shown(unres);
    EXPECT_EQ(unres[0].level, "warning");
    const string& m = unres[0].message;
    EXPECT_TRUE(contains(m, "`xq` in subckt `outer>helper`") && contains(m, "`nosuch`")) << m;
    EXPECT_TRUE(contains(m, "no visible definition of subckt `nosuch`")) << m;
    EXPECT_FALSE(contains(m, "at the top level")) << m;
    EXPECT_TRUE(unres[0].has_loc);
    EXPECT_EQ(unres[0].loc.line, 4u);
    EXPECT_EQ(copies(net, "outer>helper"), 0u);
    Json want = expected("hier_unused_nested_unres");
    EXPECT_EQ(expanded(net, "resistor"), want["totals"]["resistors"].natural());
    EXPECT_EQ(expanded_instances(net.summary()), want["totals"]["subckt_instances"].natural());

    net = load(repo("golden/cases/hier_unused_nested_cycle/deck.sp"));
    EXPECT_EQ(net.summary().errors, 0u) << shown(all_diags(net));
    const std::vector<DiagnosticRow> cycles = with_code(net, "subckt_cycle");
    ASSERT_EQ(cycles.size(), 1u) << shown(cycles);
    EXPECT_EQ(cycles[0].level, "warning");
    EXPECT_TRUE(
        contains(cycles[0].message, "`xl` in subckt `outer>loop`: it calls subckt `outer>loop`"))
        << cycles[0].message;
    EXPECT_EQ(copies(net, "outer>loop"), 0u);
    want = expected("hier_unused_nested_cycle");
    EXPECT_EQ(expanded(net, "resistor"), want["totals"]["resistors"].natural());
    EXPECT_EQ(net.summary().expanded_note, "");
}
