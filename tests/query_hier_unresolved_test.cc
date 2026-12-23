// `X` lines with no definition to bind to (`unresolved_subckt`): an Error
// where HSPICE rejects the deck, a Warning for a possible Verilog-A module or
// a subckt that an encrypted block can have.
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "query_hier.h"

using namespace query_hier;
using std::string;
using Lines = std::vector<std::uint32_t>;
using Decks = std::vector<std::pair<string, string>>;

namespace {

// The first of `diags` whose message holds `part`; a test failure when none
const DiagnosticRow* saying(const std::vector<DiagnosticRow>& diags, const string& part) {
    for (const DiagnosticRow& d : diags) {
        if (contains(d.message, part)) return &d;
    }
    ADD_FAILURE() << "no diagnostic says " << part;
    return nullptr;
}

} // namespace

TEST(HierUnresolved, GoldenHierTopNestedOnly) {
    // a top-level `X` line calls a name defined only nested in `outer`:
    // HSPICE rejects the deck
    Net net = load(repo("golden/cases/hier_top_nested_only/deck.sp"));
    EXPECT_TRUE(
        contains(string_of(expected("hier_top_nested_only")["extra"]["rejected"]),
                 "is not found for the element \"x2\""));
    const std::vector<DiagnosticRow> unres = with_code(net, "unresolved_subckt");
    ASSERT_EQ(unres.size(), 1u) << shown(unres);
    EXPECT_EQ(unres[0].level, "error");
    const string& m = unres[0].message;
    EXPECT_TRUE(contains(m, "`x2`") && contains(m, "`only`")) << m;
    EXPECT_TRUE(contains(m, "HSPICE rejects")) << m;
    EXPECT_EQ(lines_of(unres), Lines{11});
    const Summary s = net.summary();
    EXPECT_EQ(s.errors, 1u);
    EXPECT_TRUE(contains(s.expanded_note, "lower bound")) << s.expanded_note;
}

TEST(HierUnresolved, GoldenHierUnresInSubckt) {
    // `xn` in `t` resolves under x1 (an `outer`), not under x2: HSPICE
    // rejects the deck
    Net net = load(repo("golden/cases/hier_unres_in_subckt/deck.sp"));
    EXPECT_TRUE(
        contains(string_of(expected("hier_unres_in_subckt")["extra"]["rejected"]),
                 "for the element \"x2.xn\""));
    const std::vector<DiagnosticRow> unres = with_code(net, "unresolved_subckt");
    ASSERT_EQ(unres.size(), 1u) << shown(unres);
    EXPECT_EQ(unres[0].level, "error");
    const string& m = unres[0].message;
    EXPECT_TRUE(contains(m, "`xn` in subckt `t`")) << m;
    EXPECT_TRUE(contains(m, "on 1 of the 2 instance paths of `t`")) << m;
    EXPECT_EQ(lines_of(unres), Lines{4});
    EXPECT_EQ(info(net, "x1.xt.xn.ro").def, "outer>only");
    EXPECT_FALSE(net.element_info("x2.xn.ro").ok);
    const SubcktInfo t = net.subckt_info("t", all_page()).get();
    ASSERT_FALSE(t.children.empty());
    EXPECT_TRUE(t.children[0].unresolved);
    EXPECT_EQ(t.children[0].binds_to, std::vector<string>{"outer>only"});
}

// A deck without its cell library: one diagnostic for each missing name, at its
// first line on an instance path, with the number of such lines. `instances_of`
// gives the lines.
TEST(HierUnresolved, OneDiagnosticForEachMissingSubckt) {
    TempFolder folder;
    Net net = load_text(folder, "no_library",
                        "* t\n"
                        ".subckt unused a\n"
                        "xu a NAND\n"
                        "xv a nor\n"
                        "xw a nor\n"
                        ".ends\n"
                        ".subckt blk a\n"
                        "x1 a nand m=2\n"
                        "x2 a Nand w=1u\n"
                        ".ends\n"
                        "xb 1 blk\n"
                        "xc 2 blk\n"
                        "x3 3 nand\n"
                        "x4 3 inv\n");
    const std::vector<DiagnosticRow> rows = with_code(net, "unresolved_subckt");
    using Row = std::pair<string, std::uint32_t>;
    EXPECT_EQ(levels_and_lines(rows),
              (std::vector<Row>{{"warning", 4}, {"error", 8}, {"error", 14}}))
        << shown(rows);
    ASSERT_EQ(rows.size(), 3u);
    EXPECT_EQ(rows[0].message,
              "2 `X` lines, the first `xv` in subckt `unused`, call subckt `nor`, which has no "
              "visible definition where they are written. No instance path from the root reaches "
              "the lines, so HSPICE does not check them");
    EXPECT_EQ(rows[1].message,
              "3 `X` lines, the first `x1` in subckt `blk`, call subckt `nand`, which has no "
              "visible definition: HSPICE rejects the deck");
    EXPECT_EQ(rows[2].message,
              "`x4` at the top level calls subckt `inv`, which has no visible definition: HSPICE "
              "rejects the deck");

    const Paged<InstanceRef> lines = net.instances_of("NAND", all_page()).get();
    std::vector<std::pair<string, std::uint64_t>> found;
    for (const InstanceRef& ref : lines.items) found.emplace_back(ref.instance, ref.copies);
    EXPECT_EQ(found, (std::vector<std::pair<string, std::uint64_t>>{
                         {"x3", 1}, {"xu", 0}, {"x1", 2}, {"x2", 2}}));
    for (const InstanceRef& ref : lines.items) {
        EXPECT_TRUE(any_holds(ref.caveats, "no visible definition")) << ref.instance;
    }
    EXPECT_EQ(lines.items[2].m, "2");
    EXPECT_EQ(net.instances_of("nosuch", all_page()).err().kind, QueryError::Kind::NotFound);
    // The other questions about the name say who calls it
    const QueryError error = net.subckt_info("nand", all_page()).err();
    EXPECT_EQ(error.kind, QueryError::Kind::NotFound);
    EXPECT_EQ(error.message, "no visible definition of subckt `nand`: 4 `X` lines call it "
                             "(`instances_of` gives them)");
}

TEST(HierUnresolved, ALineWithADefinitionOnSomeOfItsPaths) {
    // `t` calls `only`, which exists only nested in `outer`: it resolves
    // under x1 (an `outer`), not under x2 and x3
    TempFolder folder;
    Net net = load_text(folder, "unresolved",
                        "* t\n"
                        ".subckt t a\n"
                        "xn a only\n"
                        "rt a 0 1\n"
                        ".ends\n"
                        ".subckt outer a\n"
                        ".subckt only a\n"
                        "ro a 0 1\n"
                        ".ends\n"
                        "xt a t\n"
                        ".ends\n"
                        "x1 1 outer\n"
                        "x2 2 t\n"
                        "x3 3 t\n"
                        "xm 4 missing\n");
    // on instance paths from the root: HSPICE rejects the deck (golden
    // `hier_top_nested_only`, `hier_unres_in_subckt`)
    const std::vector<DiagnosticRow> warns = with_code(net, "unresolved_subckt");
    ASSERT_EQ(warns.size(), 2u) << shown(warns);
    for (const DiagnosticRow& w : warns)
        EXPECT_EQ(w.level, "error");
    const DiagnosticRow* xn = saying(warns, "`xn`");
    ASSERT_NE(xn, nullptr);
    EXPECT_TRUE(contains(xn->message, "`only`")) << xn->message;
    EXPECT_TRUE(contains(xn->message, "2 of the 3")) << xn->message;
    EXPECT_TRUE(contains(xn->message, "HSPICE rejects")) << xn->message;
    EXPECT_EQ(lines_of({*xn}), Lines{3});
    const DiagnosticRow* xm = saying(warns, "`xm`");
    ASSERT_NE(xm, nullptr);
    EXPECT_TRUE(contains(xm->message, "`missing`")) << xm->message;
    EXPECT_EQ(copies(net, "outer>only"), 1u);
    EXPECT_EQ(copies(net, "t"), 3u);
    // the instances with no definition are not counted, and the summary says
    // so
    EXPECT_EQ(expanded(net, "resistor"), 4u);
    const Summary s = net.summary();
    EXPECT_EQ(expanded_instances(s), 5u);
    EXPECT_TRUE(contains(s.expanded_note, "unresolved_subckt")) << s.expanded_note;
    const ElementInfo x2 = info(net, "x2.xn");
    EXPECT_EQ(x2.binds_to, "");
    EXPECT_FALSE(x2.caveats.empty());
    EXPECT_EQ(info(net, "x1.xt.xn").binds_to, "outer>only");
    // a path through an instance with no definition
    EXPECT_FALSE(net.element_info("x2.xn.ro").ok);
}

TEST(HierUnresolved, VerilogACalleeIsAWarning) {
    // not probed (hspice.exe runs no Verilog-A, golden/NOTES.md "Choices not
    // probed"): with a `.hdl` line in the first run, or a visible `.model`
    // card of the callee's name whose type is not built in, an `X` line
    // with no subckt definition can call a Verilog-A module: a Warning, not
    // the Error of `hier_top_nested_only`
    TempFolder folder;
    for (const auto& [name, text] : Decks{
             {"hdl", "* t\n.hdl \"res.va\"\nv1 1 0 1\nx1 1 0 myres r=1k\n"},
             {"va_model", "* t\n.model vres myres\nv1 1 0 1\nx2 1 0 vres\n"},
             {"va_model_outer",
              "* t\n.model vres myres\n.subckt w a\nx3 a 0 vres\n.ends\nv1 1 0 1\nxw 1 w\n"},
             {"va_model_branch",
              "* t\n.if (1)\n.model vres myres\n.endif\nv1 1 0 1\nx4 1 0 vres\n"},
         }) {
        Net net = load_text(folder, name, text);
        const std::vector<DiagnosticRow> u = with_code(net, "unresolved_subckt");
        ASSERT_EQ(u.size(), 1u) << name << ": " << shown(u);
        EXPECT_EQ(u[0].level, "warning") << name;
        EXPECT_TRUE(contains(u[0].message, "Verilog-A")) << u[0].message;
        const Summary s = net.summary();
        EXPECT_EQ(s.errors, 0u) << name << ": " << shown(all_diags(net));
        EXPECT_TRUE(contains(s.expanded_note, "Verilog-A") && contains(s.expanded_note, "neither"))
            << name << ": " << s.expanded_note;
    }
    // an Error: no `.hdl` and no model card; a `.hdl` line in an `.alter`
    // block only; a model card of a built-in type (`hier_model_callee`); a
    // model card that is not visible from the `X` line (in another subckt)
    for (const auto& [name, text] : Decks{
             {"no_va", "* t\nv1 1 0 1\nx2 1 0 vres\n.op\n"},
             {"hdl_in_alter", "* t\nv1 1 0 1\nx2 1 0 vres\n.op\n.alter\n.hdl \"res.va\"\n"},
             {"builtin_model", "* t\n.model vres nmos level=1\nv1 1 0 1\nx2 1 0 vres\n"},
             {"model_elsewhere", "* t\n.subckt other a\n.model vres myres\nr1 a 0 1\n.ends\n"
                                 "v1 1 0 1\nx2 1 0 vres\nxo 1 other\n"},
             // a visible model card of a built-in type is never a Verilog-A
             // module, also with a `.hdl` line (`hier_model_callee`)
             {"hdl_builtin_model", "* t\n.hdl \"res.va\"\n.model rmod r\nv1 1 0 1\nx1 1 0 rmod\n"},
             {"hdl_builtin_model_outer", "* t\n.hdl \"res.va\"\n.model rmod r\n.subckt w a\n"
                                         "x3 a 0 rmod\n.ends\nv1 1 0 1\nxw 1 w\n"},
             // `s` (S-parameter) is a built-in type
             {"s_model", "* t\n.model smod s\nv1 1 0 1\nx1 1 0 smod\n"},
         }) {
        Net net = load_text(folder, name, text);
        const std::vector<DiagnosticRow> u = with_code(net, "unresolved_subckt");
        ASSERT_EQ(u.size(), 1u) << name << ": " << shown(u);
        EXPECT_EQ(u[0].level, "error") << name << ": " << u[0].message;
    }
}

TEST(HierUnresolved, GoldenHierModelCallee) {
    // an `X` line that calls the name of an R model card, with no `.hdl`
    // line: HSPICE rejects the deck ("Definition of model/subckt "rmod" is
    // not found for the element "x1"")
    const string rejected =
        string_of(expected("hier_model_callee")["extra"]["rejected"]);
    EXPECT_TRUE(contains(rejected, "(deck.sp:4)")) << rejected;
    Net net = load(repo("golden/cases/hier_model_callee/deck.sp"));
    const std::vector<DiagnosticRow> u = with_code(net, "unresolved_subckt");
    EXPECT_EQ(levels_and_lines(u), (std::vector<std::pair<string, std::uint32_t>>{{"error", 4}}))
        << shown(u);
    EXPECT_EQ(net.summary().errors, 1u) << shown(all_diags(net));
}

TEST(HierUnresolved, AnEncryptedBlockCanHaveTheSubckt) {
    TempFolder folder;
    Net net = load_text(folder, "encrypted",
                        "* t\n.prot freelib\nx1234\n.unprot\nv1 1 0 1\nx1 1 0 secret\n.end\n");
    const std::vector<DiagnosticRow> unres = with_code(net, "unresolved_subckt");
    ASSERT_EQ(unres.size(), 1u) << shown(unres);
    EXPECT_EQ(unres[0].level, "warning");
    EXPECT_TRUE(contains(unres[0].message, "`.prot freelib`")) << unres[0].message;
    const Summary s = net.summary();
    EXPECT_EQ(s.errors, 0u);
    EXPECT_TRUE(contains(s.expanded_note, "encrypted") && !contains(s.expanded_note, "rejects"))
        << s.expanded_note;
    // with no such block the same line is an Error
    Net plain = load_text(folder, "unres_plain", "* t\nv1 1 0 1\nx1 1 0 secret\n.end\n");
    const std::vector<DiagnosticRow> plain_unres = with_code(plain, "unresolved_subckt");
    ASSERT_FALSE(plain_unres.empty());
    EXPECT_EQ(plain_unres[0].level, "error");
}
