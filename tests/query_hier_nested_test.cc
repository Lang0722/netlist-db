// Nested definitions: which definition an `X` line binds to on each instance
// path (the nearest instance ancestor, then the text parents), `top=` a nested
// definition, and the bindings that only imagined instances of unused
// definitions would give.
#include <gtest/gtest.h>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "query_hier.h"

using namespace query_hier;
using std::string;
using Names = std::vector<string>;

namespace {

string deck_of(const string& name) { return repo("golden/cases/" + name + "/deck.sp"); }

} // namespace

TEST(HierNested, GoldenNestedDef) {
    Net net = load(deck_of("nested_def"));
    EXPECT_EQ(copies(net, "cell"), 1u);
    EXPECT_EQ(copies(net, "outer>cell"), 2u);
    EXPECT_EQ(copies(net, "outer>deep"), 1u);
    EXPECT_EQ(copies(net, "outer"), 1u);
    EXPECT_EQ(info(net, "x1.xc.rc").def, "outer>cell");
    EXPECT_EQ(info(net, "x1.xd.xc.rc").def, "outer>cell");
    EXPECT_EQ(info(net, "x2.rc").def, "cell");
    EXPECT_EQ(info(net, "x1.xc").binds_to, "outer>cell");
    EXPECT_EQ(info(net, "x1.xc").callee, "cell");
    EXPECT_EQ(info(net, "x2").binds_to, "cell");
}

TEST(HierNested, GoldenNestedDefDynamic) {
    Net net = load(deck_of("nested_def_dynamic"));
    // the one `xc` line of `deep2` gives 1 copy of the top-level `cell`
    // (under x2) and 2 copies of `outer`'s `cell` (under x1)
    EXPECT_EQ(copies(net, "cell"), 1u);
    EXPECT_EQ(copies(net, "outer>cell"), 2u);
    EXPECT_EQ(copies(net, "deep2"), 3u);
    EXPECT_EQ(copies(net, "mid"), 1u);
    EXPECT_EQ(info(net, "x1.xd.xc.rc").def, "outer>cell");
    EXPECT_EQ(info(net, "x1.xm.xd.xc.rc").def, "outer>cell");
    EXPECT_EQ(info(net, "x2.xc.rc").def, "cell");
    EXPECT_EQ(info(net, "x1.xd.xc").binds_to, "outer>cell");
    EXPECT_EQ(info(net, "x2.xc").binds_to, "cell");
    // `xc` in `deep2` calls both definitions, one X line each
    EXPECT_EQ(x_lines(row(net, "cell")), 1u);
    EXPECT_EQ(x_lines(row(net, "outer>cell")), 1u);
    const Paged<InstanceRef> top = net.instances_of("cell", all_page()).get();
    EXPECT_EQ(top.total, 1u);
    ASSERT_FALSE(top.items.empty());
    EXPECT_EQ(top.items[0].parent, "deep2");
    EXPECT_EQ(opt(top.items[0].has_copies, top.items[0].copies), 1u);
    const Paged<InstanceRef> nested = net.instances_of("outer>cell", all_page()).get();
    EXPECT_EQ(nested.total, 1u);
    ASSERT_FALSE(nested.items.empty());
    EXPECT_EQ(opt(nested.items[0].has_copies, nested.items[0].copies), 2u);
    const Summary s = net.summary();
    EXPECT_EQ(expanded(net, "resistor"), 3u);
    EXPECT_EQ(expanded_instances(s), 8u);
    // `nested_def_reach`: the nearest instance ancestor wins over the text
    // parent, and a name with no top-level definition resolves under an
    // instance of the definition that nests it (more in
    // `GoldenNestedDefReach`)
    Net reach = load(deck_of("nested_def_reach"));
    EXPECT_EQ(info(reach, "x1.xu.xd.xc.rc").def, "u>cell");
    EXPECT_EQ(info(reach, "x1.xt.xn").binds_to, "outer>only");
    // the children of `deep2` name both bindings
    const SubcktInfo deep2 = net.subckt_info("deep2", all_page()).get();
    ASSERT_EQ(deep2.children.size(), 1u);
    EXPECT_EQ(deep2.children[0].subckt, "cell");
    EXPECT_EQ(deep2.children[0].x_lines, 1u);
    EXPECT_EQ(binds(deep2.children[0]), (Names{"cell", "outer>cell"}));
    EXPECT_TRUE(with_code(net, "unresolved_subckt").empty());
}

TEST(HierNested, GoldenNestedDefReach) {
    Net net = load(deck_of("nested_def_reach"));
    // the nearest instance ancestor (`u`) wins over the text parent
    // (`outer`) of `deep`
    EXPECT_EQ(info(net, "x1.xu.xd.xc.rc").def, "u>cell");
    EXPECT_EQ(info(net, "x1.xu.xd").binds_to, "outer>deep");
    // `only` exists only nested in `outer`: it resolves under x1.xt
    EXPECT_EQ(info(net, "x1.xt.xn").binds_to, "outer>only");
    EXPECT_EQ(info(net, "x1.xt.xn.ro").def, "outer>only");
    EXPECT_EQ(copies(net, "u>cell"), 1u);
    EXPECT_EQ(copies(net, "outer>cell"), 0u);
    EXPECT_EQ(copies(net, "outer>only"), 1u);
    EXPECT_EQ(copies(net, "t"), 1u);
    // the deck has no path where `only` is missing
    EXPECT_TRUE(with_code(net, "unresolved_subckt").empty()) << shown(all_diags(net));
    EXPECT_EQ(expanded_instances(net.summary()), 6u);
}

TEST(HierNested, TopNestedDefinitionSeesItsTextParents) {
    // a choice (golden/NOTES.md, "Choices not probed"): `top=outer>deep`
    // looks up names as if `deep` were instantiated inside an `outer`
    Net net = load_top(deck_of("nested_def"), "outer>deep");
    EXPECT_EQ(info(net, "xc").binds_to, "outer>cell");
    EXPECT_EQ(info(net, "xc.rc").def, "outer>cell");
    EXPECT_EQ(copies(net, "outer>cell"), 1u);
    EXPECT_EQ(copies(net, "cell"), 0u);
    EXPECT_EQ(copies(net, "outer>deep"), 1u);
}

TEST(HierNested, GoldenHierSameNameNested) {
    // an `X` line that calls the name of a definition on its own instance
    // path binds to a nested definition: no recursion, HSPICE runs it
    Net net = load(deck_of("hier_same_name_nested"));
    EXPECT_TRUE(with_code(net, "subckt_cycle").empty());
    EXPECT_EQ(net.summary().errors, 0u) << shown(all_diags(net));
    EXPECT_EQ(info(net, "x1.xc.rin").def, "cell>cell");
    EXPECT_EQ(info(net, "x1.rout").def, "cell");
    EXPECT_EQ(info(net, "x2.xw.xt.rt2").def, "top2>top2");
    for (const char* def : {"cell", "cell>cell", "top2", "wrap", "top2>top2"})
        EXPECT_EQ(copies(net, def), 1u) << def;
}

TEST(HierNested, GoldenHierShadowOwn) {
    // a name nested in P's own definition and in an ancestor's: P's own
    // wins; the nearest instance ancestor wins over a farther one
    Net net = load(deck_of("hier_shadow_own"));
    const Json want = expected("hier_shadow_own");
    // `rc` is 1, 2, 3, 4 in `cell`, `outer>cell`, `mid>cell`, `mid2>cell`
    const Names values = {"cell", "outer>cell", "mid>cell", "mid2>cell"};
    for (const auto& [path, def] : std::vector<std::pair<string, string>>{
             {"x2.xc.rc", "mid>cell"},
             {"x1.xm.xc.rc", "mid>cell"},
             {"x1.xd.xc.rc", "outer>cell"},
             {"x1.xn.xd.xc.rc", "mid2>cell"},
         }) {
        EXPECT_EQ(info(net, path).def, def) << path;
        const Json* r = nullptr;
        for (const Json* item : want["resistors"].array()) {
            if ((*item)["path"].string() == path) r = item;
        }
        ASSERT_NE(r, nullptr) << path;
        const auto at = std::find(values.begin(), values.end(), def);
        ASSERT_NE(at, values.end()) << def;
        const double value = static_cast<double>(at - values.begin()) + 1.0;
        EXPECT_EQ((*r)["value"].number(), value) << path;
    }
    EXPECT_EQ(copies(net, "cell"), 0u);
    EXPECT_EQ(copies(net, "mid>cell"), 2u);
}

TEST(HierNested, GoldenHierUnusedCallerReach) {
    // `spare` (no instances) calls `t`, whose `xn` resolves only under an
    // `outer`. On the instance paths of `t` it resolves, and HSPICE runs the
    // deck: no diagnostic, and the bindings of `t` are those of its
    // instance paths
    TempFolder folder;
    Net net = load(deck_of("hier_unused_caller_reach"));
    EXPECT_TRUE(problems(net).empty()) << shown(problems(net));
    EXPECT_EQ(info(net, "x1.xt.xn").binds_to, "outer>only");
    const SubcktInfo t = net.subckt_info("t", all_page()).get();
    ASSERT_FALSE(t.children.empty());
    EXPECT_EQ(binds(t.children[0]), (Names{"outer>only"}));
    EXPECT_FALSE(t.children[0].unresolved);
    EXPECT_EQ(copies(net, "t"), 1u);
    // `xt` in `outer`, and `xs` in `spare` (as if at the top level)
    EXPECT_EQ(x_lines(row(net, "t")), 2u);
    EXPECT_EQ(x_lines(row(net, "outer>only")), 1u);
    // three `outer` instances: still no diagnostic
    const string text = replaced(read_file(deck_of("hier_unused_caller_reach")), "x1 1 0 outer\n",
                                 "x1 1 0 outer\nx2 1 0 outer\nx3 1 0 outer\n");
    net = load_text(folder, "unused_caller_reach3", text);
    EXPECT_TRUE(problems(net).empty()) << shown(problems(net));
    EXPECT_EQ(copies(net, "t"), 3u);
}

TEST(HierNested, BindingsOfUnusedCallersStayOutOfReachedDefinitions) {
    // `t` binds `cell` to `outer>cell` on its one instance path. The unused
    // `spare` calls `t` too: checked as if at the top level, where `cell`
    // would be the top-level one. That imagined binding is not on an
    // instance path of `t`, so the answers about `t` and `cell` leave it out
    TempFolder folder;
    Net net = load_text(folder, "imagined",
                        "* t\n"
                        ".subckt cell a\nrc a 0 1\n.ends\n"
                        ".subckt t a\nxc a cell\n.ends\n"
                        ".subckt outer a\n.subckt cell a\nrc a 0 2\n.ends\nxt a t\n.ends\n"
                        ".subckt spare a\nxs a t\n.ends\n"
                        "x1 1 outer\n");
    EXPECT_TRUE(problems(net).empty()) << shown(problems(net));
    EXPECT_EQ(x_lines(row(net, "cell")), 0u);
    EXPECT_EQ(copies(net, "cell"), 0u);
    EXPECT_EQ(x_lines(row(net, "outer>cell")), 1u);
    const SubcktInfo t = net.subckt_info("t", all_page()).get();
    ASSERT_FALSE(t.children.empty());
    EXPECT_EQ(binds(t.children[0]), (Names{"outer>cell"}));
    EXPECT_EQ(net.instances_of("cell", all_page()).get().total, 0u);
    const Paged<InstanceRef> nested = net.instances_of("outer>cell", all_page()).get();
    EXPECT_EQ(nested.total, 1u);
    ASSERT_FALSE(nested.items.empty());
    EXPECT_EQ(opt(nested.items[0].has_copies, nested.items[0].copies), 1u);
    // `t` is called by `outer` (1 copy) and by `spare` (no instances)
    std::vector<std::pair<string, std::optional<std::uint64_t>>> callers;
    for (const InstanceRef& r : net.instances_of("t", all_page()).get().items)
        callers.emplace_back(r.parent, opt(r.has_copies, r.copies));
    EXPECT_EQ(callers, (std::vector<std::pair<string, std::optional<std::uint64_t>>>{
                           {"outer", 1}, {"spare", 0}}));
    EXPECT_EQ(x_lines(row(net, "t")), 2u);
}

TEST(HierNested, UncalledNestedDefinitionsAddNoContexts) {
    // 26 levels of two definitions, each with a nested helper that no line
    // calls, each calling both definitions of the next level: the helpers
    // change no lookup, so the definitions keep one context each
    const int levels = 26;
    string text = "* t\n";
    for (int l = 0; l < levels; ++l) {
        const string n = std::to_string(l + 1);
        for (const char* x : {"a", "b"}) {
            text += ".subckt " + string(x) + std::to_string(l) +
                    " p\n.subckt help p\n.ends\nxa p a" + n + "\nxb p b" + n + "\n.ends\n";
        }
    }
    const string last = std::to_string(levels);
    text += ".subckt a" + last + " p\nr1 p 0 1\n.ends\n.subckt b" + last +
            " p\nr1 p 0 1\n.ends\nx0 1 a0\n";
    TempFolder folder;
    Net net = load_text(folder, "uncalled_nested", text);
    EXPECT_TRUE(with_code(net, "hierarchy_too_large").empty()) << shown(all_diags(net));
    EXPECT_EQ(copies(net, "a" + last), std::uint64_t{1} << (levels - 1));
    EXPECT_EQ(copies(net, "a0>help"), 0u);
    EXPECT_EQ(expanded(net, "resistor"), std::uint64_t{1} << levels);
}

TEST(HierNested, GoldenHierDupNested) {
    // two nested definitions with one name in one parent: HSPICE rejects
    // the deck at the second one
    const string rejected = expected("hier_dup_nested")["extra"]["rejected"].string().value_or("");
    EXPECT_TRUE(contains(rejected, "(deck.sp:6) duplicated subckt definition 'cell'")) << rejected;
    Net net = load(deck_of("hier_dup_nested"));
    const std::vector<DiagnosticRow> dups = with_code(net, "duplicate_subckt");
    ASSERT_EQ(dups.size(), 1u) << shown(dups);
    EXPECT_EQ(dups[0].level, "error");
    EXPECT_EQ(lines_of(dups), std::vector<std::uint32_t>{6});
    const string& m = dups[0].message;
    EXPECT_TRUE(contains(m, "HSPICE rejects this deck")) << m;
    EXPECT_TRUE(contains(m, "hier_dup_nested")) << m;
    EXPECT_FALSE(contains(m, "not tested")) << m;
    // the first definition is used
    EXPECT_EQ(info(net, "x1.xc.rc").def, "outer>cell");
}
