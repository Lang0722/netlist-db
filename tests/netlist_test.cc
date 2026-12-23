// The netlist of small decks: the parents of definitions, the definitions
// that a later one replaces, the `.alter` runs, and the joins of `.connect`.
#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "netlist/connect.h"
#include "netlist/level_nets.h"
#include "spice/levels.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "test_kit.h"

using namespace spice;
using namespace test_kit;

namespace {

std::vector<std::string_view> element_names(const Level& level) {
    std::vector<std::string_view> names;
    for (const ElementLine& line : level.elements) names.push_back(line.name());
    return names;
}

using Names = std::vector<std::string_view>;

// `a b 0`
std::string nodes_of(const ElementLine& line) {
    std::vector<std::string_view> nodes;
    line_nodes(line, nodes);
    std::string text;
    for (std::string_view node : nodes) text += (text.empty() ? "" : " ") + std::string(node);
    return text;
}

// `inside` in `count` pairs of the lines `open` and `close`
std::string nested(int count, const std::string& open, const std::string& close,
                   const std::string& inside) {
    std::string text;
    for (int k = 0; k < count; ++k) text += open + "\n";
    text += inside;
    for (int k = 0; k < count; ++k) text += close + "\n";
    return text;
}

} // namespace

TEST(Netlist, ParentIsTheDefinitionWrittenAround) {
    auto b = build(".subckt outer a\n"
                   ".subckt inner b\n"
                   "R1 b 0 1\n"
                   ".ends\n"
                   ".if (1)\n"
                   ".subckt branch c\n"
                   ".ends\n"
                   ".endif\n"
                   ".ends\n"
                   ".subckt top2 d\n"
                   ".ends\n");
    const Level& top = b->netlist.top;
    const SubcktDef* outer = top.find_subckt("outer");
    ASSERT_NE(outer, nullptr);
    EXPECT_EQ(outer->parent, nullptr);
    EXPECT_EQ(top.find_subckt("top2")->parent, nullptr);
    const SubcktDef* inner = outer->body.find_subckt("inner");
    ASSERT_NE(inner, nullptr);
    EXPECT_EQ(inner->parent, outer);
    const SubcktDef& branch = outer->body.blocks.at(0).branches.at(0).level.subckts.at(0);
    EXPECT_EQ(branch.name(), "branch");
    EXPECT_EQ(branch.parent, outer);
}

// A definition or a block below the limit (256 levels) is left out with all
// that is in it, with one error. The lines after it are read.
TEST(Netlist, ADefinitionNestedTooDeep) {
    const std::string after = "r2 b 0 2\n";
    const std::string cells = nested(300, ".subckt s a", ".ends", "r1 a 0 1\n");
    auto b = build(cells + after);
    std::size_t depth = 0;
    const Scope* scope = &b->deck.files[0]->root;
    for (; !scope->subckts.empty(); scope = &scope->subckts[0].body) ++depth;
    EXPECT_EQ(depth, 256u);
    ASSERT_EQ(scope->diagnostics.size(), 1u);
    EXPECT_EQ(scope->diagnostics[0].kind, DiagnosticKind::NestingTooDeep);
    EXPECT_EQ(element_names(b->netlist.top), Names{"r2"});

    // the levels of an included file go on from those around the include
    const std::string more = nested(200, ".subckt t a", ".ends", "r1 a 0 1\n");
    b = build(nested(200, ".subckt s a", ".ends", ".inc 'more.sp'\n") + after, {{"more.sp", more}});
    ASSERT_EQ(b->netlist.diagnostics.size(), 1u);
    EXPECT_EQ(b->netlist.diagnostics[0].diagnostic.kind, DiagnosticKind::NestingTooDeep);
    EXPECT_EQ(b->netlist.diagnostics[0].diagnostic.pos.line, 57u);
    EXPECT_EQ(element_names(b->netlist.top), Names{"r2"});

    b = build(nested(300, ".if (1)", ".endif", "r1 a 0 1\n") + after);
    ASSERT_EQ(b->netlist.diagnostics.size(), 1u);
    EXPECT_EQ(b->netlist.diagnostics[0].diagnostic.kind, DiagnosticKind::NestingTooDeep);
    EXPECT_EQ(element_names(b->netlist.top), Names{"r2"});
    EXPECT_EQ(b->netlist.top.blocks.size(), 1u);
}

// An error in a value does not take the device out of the netlist, nor the
// connections that it makes. (`'x` is a quote that does not close.)
TEST(Netlist, ALineWithAnErrorKeepsItsNodes) {
    struct Row {
        std::string line, nodes;
    };
    const Row rows[] = {
        {"R1 a b", "a b"},
        {"R1 a b 'x m=2", "a b"},
        {"R1 a b 1k m=2 foo", "a b"},
        {"C1 a b 1p ic=1 2p", "a b"},
        {"L1 a b l=1n 'x", "a b"},
        {"V1 a 0 dc 'v", "a 0"},
        {"V1 a 0 pulse(0 1 1n", "a 0"},
        {"I1 a 0 1m foo", "a 0"},
        {"M1 d g s b nch l=1u w='w", "d g s b"},
        {"M1 d g s b nch w='w", "d g s b"},
        {"M1 d g s b 2N7002 w=1u", "d g s b"},
        {"Q1 c b e 2N2222", "c b e"},
        {"Q1 c b e s t vbic", "c b e s t"},
        {"D1 a k 1N4148", "a k"},
        {"D1 a k s dio area=2", "a k s"},
        {"D1 a k dio 1 2 3", "a k"},
        {"X1 a b inv w=1u m='n", "a b"},
        {"X1 a b inv w='w", "a b"},
        {"E1 o 0 opamp p n", "o 0"},
        {"G1 o 0 p n 'gm", "o 0 p n"},
        {"J1 d g s jf w='w", "d g s jf"},
    };
    for (const Row& row : rows) {
        auto b = build(row.line + "\nR9 c 0 1k\n");
        EXPECT_EQ(b->netlist.diagnostics.size(), 1u) << row.line;
        const std::vector<ElementLine>& lines = b->netlist.top.elements;
        ASSERT_EQ(lines.size(), 2u) << row.line;
        EXPECT_TRUE(lines[0].has_error()) << row.line;
        EXPECT_FALSE(lines[1].has_error()) << row.line;
        EXPECT_EQ(nodes_of(lines[0]), row.nodes) << row.line;
    }
    // Here the nodes are not known: too few words, or one that does not read
    // among those that can be nodes
    for (const std::string line :
         {"R1 a", "V1 {a} 0 1", "D1 a k", "M1 d g s", "M1 d g s {b} nch w=1u", "Q1 c b {e} npn",
          "X1 a {b} inv w=1u", "J1 {d} g s jf"}) {
        auto b = build(line + "\nR9 c 0 1k\n");
        EXPECT_EQ(b->netlist.diagnostics.size(), 1u) << line;
        EXPECT_EQ(element_names(b->netlist.top), Names{"R9"}) << line;
    }
}

// The words that were read before the error
TEST(Netlist, WhatALineWithAnErrorKeeps) {
    auto b = build("D1 a k s dio area=2\n"
                   "Q1 c b e 2N2222\n"
                   "X1 a b inv w=1u m='n\n"
                   "X2 a b inv w='w\n"
                   "R1 a b 1k foo\n"
                   "M1 d g s b 2N7002 w=2u l=1u\n");
    const Level& top = b->netlist.top;
    ASSERT_EQ(top.elements.size(), 6u);
    const ElementLine& d1 = top.elements[0];
    EXPECT_EQ(d1.text(d1.diode().model), "dio");
    EXPECT_EQ(d1.diode().params.size(), 1u);
    const ElementLine& q1 = top.elements[1];
    EXPECT_EQ(q1.text(q1.bjt().model), "2N2222");
    const ElementLine& x1 = top.elements[2];
    EXPECT_EQ(x1.text(x1.subckt_call().subckt), "inv");
    EXPECT_EQ(x1.subckt_call().params.size(), 1u);
    // (`w` is a key, not the name of the subckt)
    const ElementLine& x2 = top.elements[3];
    EXPECT_EQ(x2.text(x2.subckt_call().subckt), "inv");
    const ElementLine& r1 = top.elements[4];
    EXPECT_EQ(r1.passive().word.as_number(), 1000.0);
    const ElementLine& m1 = top.elements[5];
    EXPECT_EQ(m1.text(m1.mosfet().model), "2N7002");
    EXPECT_EQ(m1.mosfet().params.size(), 2u);
}

// HSPICE runs `C1 a b 1p cmod` (golden `cap_value_model`): no error of the parser
TEST(Netlist, ACapacitorWithItsValueBeforeItsModel) {
    auto b = build("C1 a b 1p cmod\n.model cmod c\n");
    EXPECT_TRUE(b->netlist.diagnostics.empty());
    ASSERT_EQ(b->netlist.top.elements.size(), 1u);
    EXPECT_FALSE(b->netlist.top.elements[0].has_error());
}

// golden `dup_subckt`: the later definition replaces the earlier one in its
// place; HSPICE rejects the deck
TEST(Netlist, ReplacedDefinitionsAreKept) {
    auto b = build(".subckt a x\nR1 x 0 1\n.ends\n"
                   ".subckt b y\n.ends\n"
                   ".SUBCKT A x\nR2 x 0 2\n.ends\n"
                   ".subckt a x\nR3 x 0 3\n.ends\n");
    const Level& top = b->netlist.top;
    ASSERT_EQ(top.subckts.size(), 2u);
    const SubcktDef& a = top.subckts[0];
    EXPECT_EQ(element_names(a.body), Names{"R3"});
    ASSERT_EQ(a.replaced.size(), 2u);
    EXPECT_EQ(a.replaced[0].pos.line, 2u);
    EXPECT_EQ(a.replaced[1].pos.line, 7u);
    EXPECT_EQ(a.replaced[0].file, a.file);
    EXPECT_TRUE(top.subckts[1].replaced.empty());
    ASSERT_EQ(b->netlist.diagnostics.size(), 2u);
    EXPECT_EQ(b->netlist.diagnostics[0].diagnostic.kind, DiagnosticKind::DuplicateSubckt);
    EXPECT_TRUE(b->netlist.has_errors);
}

// golden `inc_twice_params`: HSPICE rejects a second card of a name at its
// level. An `.if` branch is not the level around it.
TEST(Netlist, ASecondModelOfANameIsAnError) {
    auto b = build(".model m nmos\n"
                   ".model n nmos\n"
                   ".MODEL M pmos\n"
                   ".subckt s a\n.model m nmos\n.model k r\n.model k r\n.ends\n"
                   ".if (1)\n.model n nmos\n.else\n.model n pmos\n.endif\n");
    std::vector<std::string> found;
    for (const NetlistDiagnostic& nd : b->netlist.diagnostics) {
        EXPECT_EQ(nd.diagnostic.kind, DiagnosticKind::DuplicateModel);
        found.push_back(std::to_string(nd.diagnostic.pos.line) + ": " + nd.diagnostic.message);
    }
    EXPECT_EQ(found, (std::vector<std::string>{
                         "8: Duplicate definition of model `k`: the first is at line 7",
                         "4: Duplicate definition of model `M`: the first is at line 2"}));
    EXPECT_TRUE(b->netlist.has_errors);
    EXPECT_EQ(b->netlist.top.models.size(), 3u);
}

// Deck `data_twice` of scripts/hspice_kit/analyses
TEST(Netlist, ASecondDataBlockOfANameIsAnError) {
    auto b = build(".data d a\n1\n.enddata\n.data e a\n1\n.enddata\n.data D a\n2\n.enddata\n");
    ASSERT_EQ(b->netlist.diagnostics.size(), 1u);
    const Diagnostic& d = b->netlist.diagnostics[0].diagnostic;
    EXPECT_STREQ(kind_name(d.kind), "duplicate_data");
    EXPECT_FALSE(d.is_warning());
    EXPECT_EQ(d.message, "Duplicate definition of `.data` block `D`: the first is at line 2");
    EXPECT_EQ(d.pos.line, 8u);
}

// HSPICE reads a file again at each `.include` of it (golden `inc_twice`,
// `inc_twice_params`).
TEST(Netlist, TheDefinitionsOfAFileThatIsReadTwice) {
    TempFolder folder;
    folder.write("a.inc", "* a\n.model m nmos\n.subckt s a\nR1 a 0 1\n.ends\n");
    test_kit::Built b(folder.write("deck.sp", "* t\n.inc 'a.inc'\n.inc 'a.inc'\n").string());
    std::vector<std::string> found;
    for (const NetlistDiagnostic& nd : b.netlist.diagnostics) {
        found.push_back(nd.diagnostic.message);
    }
    EXPECT_EQ(found, (std::vector<std::string>{
                         "Duplicate definition of subckt `s`: its file is read twice",
                         "Duplicate definition of model `m`: its file is read twice"}));
}

// golden `alter`: each run after the first is the statements of its block
TEST(Netlist, AlterRunsAreLevels) {
    auto b = build("R1 a 0 1\n"
                   ".alter one\n"
                   "R2 a 0 2\n"
                   ".inc 'more.sp'\n"
                   ".alter two\n"
                   ".param p=3\n",
                   {{"more.sp", "R3 a 0 3\n"}});
    const Netlist& n = b->netlist;
    EXPECT_EQ(element_names(n.top), Names{"R1"});
    ASSERT_EQ(n.alters.size(), 2u);
    EXPECT_EQ(element_names(n.alters[0]), (Names{"R2", "R3"}));
    EXPECT_TRUE(n.alters[1].elements.empty());
    ASSERT_EQ(n.alters[1].params.size(), 1u);
    EXPECT_EQ(n.alters[1].params[0].text(n.alters[1].params[0]->key), "p");
}

TEST(Netlist, AlterInAnIncludedFileStartsARun) {
    auto b = build("R1 a 0 1\n.inc 'more.sp'\nR4 a 0 4\n",
                   {{"more.sp", "R2 a 0 2\n.alter\nR3 a 0 3\n"}});
    const Netlist& n = b->netlist;
    EXPECT_EQ(element_names(n.top), (Names{"R1", "R2"}));
    ASSERT_EQ(n.alters.size(), 1u);
    EXPECT_EQ(element_names(n.alters[0]), (Names{"R3", "R4"}));
}

// The lines after it in the file are not read, with one error at the line
TEST(Netlist, AlterInAFileReadIntoASubcktBody) {
    auto b = build(".subckt holder a b\n.inc 'alt.sp'\nr9 a b 9\n.ends\n",
                   {{"alt.sp", "r1 a b 1\n.alter\nr2 a b 2\n.alter\n"}});
    const Netlist& n = b->netlist;
    EXPECT_TRUE(n.alters.empty());
    ASSERT_EQ(n.top.subckts.size(), 1u);
    EXPECT_EQ(element_names(n.top.subckts[0].body), (Names{"r1", "r9"}));
    ASSERT_EQ(n.diagnostics.size(), 1u);
    EXPECT_EQ(n.diagnostics[0].diagnostic.kind, DiagnosticKind::AlterInSubckt);
    EXPECT_EQ(n.diagnostics[0].diagnostic.pos.line, 2u);
    EXPECT_TRUE(n.has_errors);
}

// Each top file is read for itself: a run and an open block end with it.
TEST(Netlist, TopFilesDoNotReachIntoEachOther) {
    TempFolder folder;
    const std::string design =
        folder.write("design.sp", "* t\nr1 a 0 1\n.alter\nr2 a 0 2\n").string();
    const std::string open = folder.write("open.sp", "* t\n.if (0)\nr3 a 0 3\n").string();
    const std::string supplies = folder.write("supplies.sp", "* t\nv1 a 0 1\n").string();
    const Deck deck = parse_deck({design, open, supplies});
    const Netlist n = build_netlist(deck);
    EXPECT_EQ(element_names(n.top), (Names{"r1", "v1"}));
    ASSERT_EQ(n.alters.size(), 1u);
    EXPECT_EQ(element_names(n.alters[0]), Names{"r2"});
    ASSERT_EQ(n.diagnostics.size(), 1u);
    EXPECT_EQ(n.diagnostics[0].diagnostic.kind, DiagnosticKind::MissingEndif);
    EXPECT_EQ(n.diagnostics[0].file->path, open);
}

TEST(Netlist, ConnectStatementsInOrderWithTheirBranches) {
    auto b = build(".connect a b\n"
                   ".if (1)\n.connect c d\n.else\n.connect e f\n.endif\n"
                   ".connect g h\n");
    TopLevel top = top_level(b->netlist);
    auto statements = in_order(b->netlist.top, top.active.branches, &Level::connects,
                               &BlockPlace::connects);
    std::vector<std::string_view> firsts;
    for (const Item<Connect>* c : statements) firsts.push_back(c->text((*c)->node1));
    EXPECT_EQ(firsts, (Names{"a", "c", "g"}));
}

// The last line that defines a name wins (golden `dup_param`, `func_redef`),
// also when the lines before it are in an `.if` block, or in a block of that.
TEST(Netlist, TheLastLineOfANameWinsAroundABlock) {
    auto b = build(".param before=1 after=1 nested=1\n.param f(x)='x*1' g(x)='x*1'\n"
                   ".if (1)\n"
                   ".param before=2 after=2\n.param f(x)='x*2' g(x)='x*2'\n"
                   ".if (1)\n.param nested=2 inner=2\n.param inner=3\n.endif\n"
                   ".endif\n"
                   ".param after=3 after=4\n.param nested=5\n.param g(x)='x*3'\n");
    TopLevel top = top_level(b->netlist);
    EXPECT_EQ(top.scope.get("before").value, 2.0);
    EXPECT_EQ(top.scope.get("after").value, 4.0);
    EXPECT_EQ(top.scope.get("nested").value, 5.0);
    EXPECT_EQ(top.scope.get("inner").value, 3.0);
    EXPECT_EQ(top.scope.eval_text("f(1)").value, 2.0);
    EXPECT_EQ(top.scope.eval_text("g(1)").value, 3.0);
}

namespace {

// The joins of the `.connect` lines `lines` at a level with `ports` whose
// element lines use `used`
struct Joined {
    std::unique_ptr<Built> built;
    ConnectJoins joins;
};

Joined join(const std::string& lines, const Names& ports, const Names& used) {
    Joined out;
    out.built = build(lines);
    std::vector<const Item<Connect>*> statements;
    for (const Item<Connect>& c : out.built->netlist.top.connects) statements.push_back(&c);
    out.joins = join_nodes(statements, ports, used);
    return out;
}

const Names kUsed = {"a", "b", "c", "d", "n", "m", "Nb", "x1.n", "vdd"};

} // namespace

// The decks are those of scripts/hspice_kit/connect.
TEST(ConnectJoins, NetKeepsTheFirstNodeOfItsFirstStatement) {
    // `connect_basic`
    EXPECT_EQ(join(".connect a b\n", {}, kUsed).joins.node_of("b"), "a");
    // `connect_chain`, `connect_second_kept`, `connect_first_replaced`
    for (const char* second : {".connect b c\n", ".connect c b\n", ".connect c a\n"}) {
        Joined j = join(std::string(".connect a b\n") + second, {}, kUsed);
        EXPECT_EQ(j.joins.node_of("b"), "a");
        EXPECT_EQ(j.joins.node_of("c"), "a");
        EXPECT_EQ(j.joins.node_of("a"), "a");
    }
    // `connect_chain_rev`
    EXPECT_EQ(join(".connect b c\n.connect a b\n", {}, kUsed).joins.node_of("a"), "b");
    // `connect2_two_groups`, `connect2_groups_rev`: the older net wins
    Joined two = join(".connect a b\n.connect c d\n.connect d b\n", {}, kUsed);
    EXPECT_EQ(two.joins.node_of("c"), "a");
    EXPECT_EQ(two.joins.node_of("d"), "a");
    EXPECT_TRUE(two.joins.problems.empty());
    // any letter case: the name as the statement writes it
    EXPECT_EQ(join(".connect A b\n", {}, kUsed).joins.node_of("B"), "A");
}

TEST(ConnectJoins, GroundMakesTheNetGround) {
    // `connect_ground_first`
    Joined first = join(".connect 0 n\n", {}, kUsed);
    EXPECT_EQ(first.joins.node_of("n"), "0");
    EXPECT_TRUE(first.joins.problems.empty());
    // `connect3_ground_group_second`
    EXPECT_EQ(join(".connect 0 a\n.connect b a\n", {}, kUsed).joins.node_of("b"), "0");
    // `connect_ground_second`: ground is replaced, and HSPICE rejects the deck
    Joined second = join(".connect n GND\n", {}, kUsed);
    EXPECT_EQ(second.joins.node_of("n"), "0");
    ASSERT_EQ(second.joins.problems.size(), 1u);
    EXPECT_EQ(second.joins.problems[0].kind, ConnectProblem::Kind::GroundReplaced);
    EXPECT_EQ(second.joins.problems[0].node, "n");
    // `connect3_ground_joins_group`
    Joined group = join(".connect a b\n.connect 0 a\n", {}, kUsed);
    EXPECT_EQ(group.joins.node_of("b"), "0");
    ASSERT_EQ(group.joins.problems.size(), 1u);
    EXPECT_EQ(group.joins.problems[0].statement, 1u);
    EXPECT_EQ(group.joins.problems[0].node, "a");
}

TEST(ConnectJoins, UnusedNodeIgnoresTheStatement) {
    // `connect_unused_node`, `connect2_unused_first`
    for (const char* line : {".connect a zz\n", ".connect zz a\n"}) {
        Joined j = join(line, {}, kUsed);
        EXPECT_EQ(j.joins.node_of("a"), "a");
        ASSERT_EQ(j.joins.problems.size(), 1u);
        EXPECT_EQ(j.joins.problems[0].kind, ConnectProblem::Kind::Unused);
        EXPECT_EQ(j.joins.problems[0].node, "zz");
    }
    // `connect3_through_unused`: another `.connect` does not use a node
    Joined through = join(".connect a zz\n.connect zz b\n", {}, kUsed);
    EXPECT_EQ(through.joins.node_of("b"), "b");
    EXPECT_EQ(through.joins.problems.size(), 2u);
    // a port is used; ground is always used
    EXPECT_EQ(join(".connect p a\n", {"p"}, kUsed).joins.node_of("a"), "p");
    EXPECT_EQ(join(".connect a ground\n", {}, kUsed).joins.node_of("a"), "0");
}

TEST(ConnectJoins, ProblemsOfTheForm) {
    // `connect_same_node`, `connect_case`: nothing is joined
    for (const char* line : {".connect a a\n", ".connect Nb nb\n", ".connect 0 gnd\n"}) {
        Joined j = join(line, {}, kUsed);
        EXPECT_TRUE(j.joins.joined.empty());
        ASSERT_EQ(j.joins.problems.size(), 1u);
        EXPECT_EQ(j.joins.problems[0].kind, ConnectProblem::Kind::SameNode);
    }
    // `connect_two_ports`: joined, and HSPICE rejects the definition
    Joined ports = join(".connect p q\n", {"p", "Q"}, kUsed);
    EXPECT_EQ(ports.joins.node_of("q"), "p");
    ASSERT_EQ(ports.joins.problems.size(), 1u);
    EXPECT_EQ(ports.joins.problems[0].kind, ConnectProblem::Kind::TwoPorts);
    // `connect_hier_name`: a name with a `.` joins only a node of this level
    Joined hier = join(".connect m x1.n\n.connect n x2.n\n", {}, kUsed);
    EXPECT_EQ(hier.joins.node_of("x1.n"), "m");
    ASSERT_EQ(hier.joins.problems.size(), 2u);
    EXPECT_EQ(hier.joins.problems[0].kind, ConnectProblem::Kind::Hierarchical);
    EXPECT_EQ(hier.joins.problems[0].node, "x1.n");
    EXPECT_EQ(hier.joins.problems[1].kind, ConnectProblem::Kind::Hierarchical);
    EXPECT_EQ(hier.joins.node_of("n"), "n");
}
