// `.connect`: the statements in `subckt_info` and `summary`, and the nets
// that they join in `net_info`, `trace_net` and `element_info`. HSPICE ran
// the decks of `scripts/hspice_kit/connect` that the tests name (see
// `golden/NOTES.md`, "Nodes and nets"); the rest are the choices of
// "Choices not probed", `.connect`.
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "query_kit.h"

using namespace query_kit;
using std::string;

namespace {

using Statement = std::tuple<string, string, std::uint32_t, std::optional<std::uint32_t>, bool>;

// (node1, node2, line, alter, in_if) of each statement
std::vector<Statement> statements(const std::vector<ConnectStatement>& connects) {
    std::vector<Statement> out;
    for (const ConnectStatement& c : connects) {
        out.emplace_back(c.node1, c.node2, c.loc.line, opt(c.alter != 0, c.alter), c.in_if);
    }
    return out;
}

NetInfo info(const Net& net, const string& scope, const string& name) {
    const Reply<NetInfo> reply = net.net_info(scope, name, NetView::Logical, all_page());
    EXPECT_TRUE(reply.ok) << "net_info(" << scope << ", " << name << "): " << reply.error.message;
    return reply.answer;
}

// `text` with the directory of each `main.sp` path taken out
string no_dirs(const string& text) {
    string out;
    std::size_t at = 0;
    while (at <= text.size()) {
        std::size_t end = text.find(' ', at);
        if (end == string::npos) end = text.size();
        string word = text.substr(at, end - at);
        const std::size_t slash = word.find('/');
        const std::size_t main = word.rfind("/main.sp");
        if (slash != string::npos && main != string::npos) {
            word = word.substr(0, slash) + word.substr(main + 1);
        }
        if (at > 0) out += ' ';
        out += word;
        at = end + 1;
    }
    return out;
}

// The caveats that mention `.connect`, with the directories of the places
// taken out (`main.sp:2`)
std::vector<string> connect_caveats(const std::vector<string>& caveats) {
    std::vector<string> out;
    for (const string& c : caveats) {
        if (contains(c, ".connect")) out.push_back(no_dirs(c));
    }
    return out;
}

using HopRow = std::tuple<string, string, string, string>;

// The (from_net, to_scope, to_net, direction) of each hop of a trace
std::vector<HopRow> hops(const NetTrace& trace) {
    std::vector<HopRow> out;
    for (const Hop& h : trace.hops.items) {
        out.emplace_back(h.from_net, h.to_scope, h.to_net, h.up ? "up" : "down");
    }
    return out;
}

// The node that the message of a Warning `connect_unused` names
string named_node(const string& message) {
    const std::size_t start = message.find(" names `");
    if (start == string::npos) return "";
    const std::size_t from = start + 8;
    return message.substr(from, message.find('`', from) - from);
}

std::vector<string> named_nodes(const std::vector<DiagnosticRow>& diags) {
    std::vector<string> out;
    for (const DiagnosticRow& d : diags)
        out.push_back(named_node(d.message));
    return out;
}

Pairs sorted(Pairs pairs) {
    std::sort(pairs.begin(), pairs.end());
    return pairs;
}

string dspf_included_deck() { return read_file(repo("golden/cases/dspf_included/deck.sp")); }

// `text` with its first `.ENDS` replaced by `with`
string at_first_ends(string text, const string& with) {
    const std::size_t at = text.find(".ENDS");
    EXPECT_NE(at, string::npos);
    if (at != string::npos) text.replace(at, 5, with);
    return text;
}

} // namespace

TEST(Connect, StatementsListed) {
    TempFolder folder;
    Net net = load_text(folder, "listed",
                        "* t\n.subckt s p q\n.connect p n\n.if (1)\n.connect n m\n.endif\nR1 m q "
                        "1\n.ends\n"
                        ".subckt plain z\nR1 z 0 1\n.ends\n.connect A b\nX1 a b s\nX2 c "
                        "plain\n.alter\n.connect a c\n");
    const SubcktInfo s = net.subckt_info("s", all_page()).get();
    EXPECT_EQ(statements(s.connects), (std::vector<Statement>{{"p", "n", 3, std::nullopt, false},
                                                              {"n", "m", 5, std::nullopt, true}}));
    // each name as its own line writes it (`.alter` writes `a`)
    EXPECT_EQ(
        statements(net.summary().top_level_connects),
        (std::vector<Statement>{{"A", "b", 12, std::nullopt, false}, {"a", "c", 16, 1, false}}));
    // the fields are in the JSON only when there are statements
    EXPECT_FALSE(json(net.subckt_info("plain", all_page()).get()).has("connects"));
    const Json written = json(s);
    EXPECT_EQ(written["connects"][1]["in_if"].boolean(), true);
    EXPECT_TRUE(written["connects"][0]["alter"].is_null());
}

TEST(Connect, EveryStatementIsListed) {
    string text = "* t\nR1 n0 0 1\n";
    for (int k = 0; k < 600; ++k)
        text += ".connect n0 m" + std::to_string(k) + "\n";
    TempFolder folder;
    const Summary sum = load_text(folder, "many", text).summary();
    ASSERT_EQ(sum.top_level_connects.size(), 600u);
    EXPECT_EQ(sum.top_level_connects[599].node2, "m599");
    EXPECT_FALSE(
        json(load_text(folder, "none", "* t\nR1 a 0 1\n").summary()).has("top_level_connects"));
}

TEST(Connect, JoinedNodesAreOneNet) {
    // `.connect a b`: one net, named `a`; asking for `b` answers for `a`
    TempFolder folder;
    Net net = load_text(folder, "basic", "* t\n.connect a b\nR1 a 0 1\nR2 b 0 1\nR3 c 0 1\n");
    const NetInfo a = info(net, "", "a");
    EXPECT_EQ(pins(a), (Pairs{{"r1", "1"}, {"r2", "1"}}));
    EXPECT_EQ(a.net, "a");
    EXPECT_EQ(a.total, 2u);
    EXPECT_EQ(connect_caveats(a.caveats),
              std::vector<string>{
                  "net `a` joins 2 nodes by `.connect` (main.sp:2): `a`, `b`. HSPICE evaluates "
                  "them as one node (HSPICE keeps the first node of the first `.connect` "
                  "statement of the net, measured: decks of `scripts/hspice_kit/connect`), so "
                  "the pins of all of them are listed"});
    const NetInfo b = info(net, "", "b");
    EXPECT_EQ(pins(b), pins(a));
    EXPECT_EQ(b.net, "a");
    const std::vector<string> b_caveats = connect_caveats(b.caveats);
    ASSERT_EQ(b_caveats.size(), 2u);
    EXPECT_EQ(b_caveats[0],
              "`b` is joined to `a` by `.connect` (main.sp:2): HSPICE evaluates the joined nodes "
              "as one node, `a` (HSPICE keeps the first node of the first `.connect` statement "
              "of the net, measured: decks of `scripts/hspice_kit/connect`). This answer is for "
              "that net");
    // a net that no statement joins has no such caveat
    const NetInfo c = info(net, "", "c");
    EXPECT_TRUE(connect_caveats(c.caveats).empty()) << joined(c.caveats);
    EXPECT_EQ(pins(c), (Pairs{{"r3", "1"}}));
}

TEST(Connect, KeptNodeByStatementOrder) {
    // the nodes that statements join make groups, and a group keeps the name
    // of its oldest part (decks of `scripts/hspice_kit/connect`)
    TempFolder folder;
    auto deck = [&](const string& name, const string& stmts) {
        return load_text(folder, name, "* t\n" + stmts + "R1 a 0 1\nR2 b 0 1\nR3 c 0 1\n");
    };
    for (const auto& [name, stmts, kept] : std::vector<std::tuple<string, string, string>>{
             {"chain", ".connect a b\n.connect b c\n", "a"},
             {"chain_rev", ".connect b c\n.connect a b\n", "b"},
             {"second_kept", ".connect a b\n.connect c b\n", "a"},
             {"first_replaced", ".connect a b\n.connect c a\n", "a"},
             {"repeated", ".connect a b\n.connect a b\n.connect b c\n", "a"},
         }) {
        Net net = deck(name, stmts);
        for (const char* asked : {"a", "b", "c"}) {
            const NetInfo i = info(net, "", asked);
            EXPECT_EQ(i.net, kept) << name << ": " << asked;
            EXPECT_EQ(i.total, 3u) << name << ": " << asked;
        }
    }
    // a repeated statement is listed with the others
    Net net = deck("repeated_places", ".connect a b\n.connect a b\n");
    NetInfo a = info(net, "", "a");
    const std::vector<string> places = connect_caveats(a.caveats);
    ASSERT_FALSE(places.empty());
    EXPECT_TRUE(starts_with(
        places[0], "net `a` joins 2 nodes by `.connect` (main.sp:2, main.sp:3): `a`, `b`."))
        << joined(a.caveats);
    // `.connect a a` and `.connect A a` join nothing (a warning)
    net = deck("self", ".connect a a\n.connect A a\n");
    a = info(net, "", "a");
    EXPECT_EQ(a.total, 1u);
    EXPECT_TRUE(connect_caveats(a.caveats).empty()) << joined(a.caveats);
    EXPECT_EQ(with_code(net, "connect_same_node").size(), 2u);
}

TEST(Connect, GroundAndGlobalKeepTheirNames) {
    // a name of ground makes the joined net ground, on either side; but
    // HSPICE rejects the deck when ground is not the first node of the first
    // statement of the net (decks `connect_ground_first`,
    // `connect_ground_second`)
    TempFolder folder;
    for (const auto& [name, stmt, rejected] : std::vector<std::tuple<string, string, bool>>{
             {"ground_first", ".connect 0 n\n", false},
             {"ground_second", ".connect n gnd\n", true},
         }) {
        Net net = load_text(folder, name, "* t\n" + stmt + "R1 n x 1\nR2 x 0 1\n");
        const NetInfo n = info(net, "", "n");
        EXPECT_TRUE(n.is_ground) << name;
        EXPECT_EQ(n.net, "0") << name;
        EXPECT_EQ(pins(n), (Pairs{{"r1", "1"}, {"r2", "2"}})) << name;
        const std::vector<string> c = connect_caveats(n.caveats);
        ASSERT_GE(c.size(), 2u) << joined(c);
        EXPECT_TRUE(starts_with(c[0], "`n` is joined to ground by `.connect`")) << joined(c);
        EXPECT_TRUE(contains(
            c[1], "A name of ground makes the joined net ground (deck `connect_ground_first`)"))
            << joined(c);
        EXPECT_EQ(contains(c[1], "HSPICE replaces ground"), rejected) << joined(c);
        const std::vector<DiagnosticRow> errors = with_code(net, "connect_ground");
        ASSERT_EQ(errors.size(), rejected ? 1u : 0u) << name;
        if (rejected) {
            EXPECT_EQ(errors[0].level, "error");
            EXPECT_EQ(errors[0].message,
                      "`.connect n gnd` at the top level joins ground to a net that keeps the "
                      "name `n`: HSPICE replaces ground by that node (\"Node 0 is replaced by "
                      "node n\") and rejects the deck (\"No connections on ground node\", decks "
                      "`connect_ground_second`, `connect3_ground_joins_group` of "
                      "`scripts/hspice_kit/connect`). Ground is kept only as the first node of "
                      "the first statement of its net. Answers read the net as ground");
            EXPECT_TRUE(contains(net.summary().expanded_note,
                                 "caveat: 1 `.connect` statement on instance paths replaces "
                                 "ground by another node, and HSPICE rejects the deck "
                                 "(diagnostic `connect_ground`)"))
                << name;
        }
        // asked by a name of ground: shown as asked
        EXPECT_EQ(info(net, "", "GND").net, "GND");
    }
    // a `.global` name kept: the joined net is that `.global` net, so a trace
    // stops there (deck `connect3_global_first`)
    Net net = load_text(folder, "global",
                        "* t\n.global vdd\n.subckt s p\n.connect vdd n\nR1 n p 1\nR9 vdd 0 "
                        "1\n.ends\nX1 a s\nV1 vdd 0 1\n");
    NetInfo n = info(net, "x1", "n");
    EXPECT_TRUE(n.is_global);
    EXPECT_EQ(n.net, "vdd");
    EXPECT_EQ(pins(n), (Pairs{{"r1", "1"}, {"r9", "1"}}));
    const NetTrace t = net.trace_net("x1", "n", TraceDir::Both, 5, all_page()).get();
    EXPECT_TRUE(t.hops.items.empty());
    EXPECT_EQ(t.net, "vdd");
    // a local name kept: in the subckt, the `.global` name that it replaces
    // is that local net, and the `.global` net of the top level does not
    // change (deck `connect2_global_used`)
    net = load_text(folder, "global_replaced",
                    "* t\n.global vdd\n.subckt s p\n.connect n vdd\nR1 n p 1\nR9 vdd 0 "
                    "1\n.ends\nX1 a s\nV1 vdd 0 1\n");
    NetInfo v = info(net, "x1", "vdd");
    EXPECT_FALSE(v.is_global);
    EXPECT_EQ(v.net, "n");
    EXPECT_EQ(pins(v), (Pairs{{"r1", "1"}, {"r9", "1"}}));
    const std::vector<string> replaced = connect_caveats(v.caveats);
    ASSERT_GE(replaced.size(), 2u);
    EXPECT_TRUE(ends_with(replaced[1],
                          ". The `.global` name `vdd` is this net in `s` only: the `.global` net "
                          "of the other levels does not change (decks `connect2_global_used`, "
                          "`connect2_two_globals_used`)"))
        << joined(v.caveats);
    const NetInfo top = info(net, "", "vdd");
    EXPECT_TRUE(top.is_global);
    EXPECT_EQ(pins(top), (Pairs{{"v1", "1"}}));
    // two `.global` names: one net in the subckt only (deck
    // `connect2_two_globals_used`)
    net = load_text(folder, "two_globals",
                    "* t\n.global vdd vss\n.subckt s p\n.connect vdd vss\nR1 vdd p 1\nR2 vss p "
                    "1\n.ends\n"
                    "X1 a s\nV1 vdd 0 1\nR3 vss 0 1\n");
    v = info(net, "x1", "vss");
    EXPECT_EQ(v.net, "vdd");
    EXPECT_TRUE(v.is_global);
    EXPECT_EQ(pins(v), (Pairs{{"r1", "1"}, {"r2", "1"}}));
    EXPECT_EQ(pins(info(net, "", "vss")), (Pairs{{"r3", "1"}}));
}

TEST(Connect, PortJoinedToInternalNode) {
    // `.connect n p` in a subckt: `n` is kept, and it is the port's net, so a
    // trace goes up and down through the port
    TempFolder folder;
    Net net = load_text(folder, "port",
                        "* t\n.subckt s p q\n.connect n p\nR1 n q 1\n.ends\nX1 a b s\nR9 a 0 1\n");
    const NetInfo n = info(net, "x1", "n");
    EXPECT_TRUE(n.is_port);
    EXPECT_EQ(n.net, "n");
    EXPECT_EQ(pins(n), (Pairs{{"r1", "1"}}));
    const NetInfo p = info(net, "x1", "p");
    EXPECT_EQ(p.net, "n");
    EXPECT_TRUE(p.is_port);
    const NetTrace up = net.trace_net("x1", "n", TraceDir::Up, 5, all_page()).get();
    EXPECT_EQ(hops(up), (std::vector<HopRow>{{"n", "", "a", "up"}}));
    EXPECT_TRUE(std::any_of(up.caveats.begin(), up.caveats.end(), [](const string& c) {
        return starts_with(c, "`n` in `x1` joins the nodes n, p by `.connect`: HSPICE evaluates "
                              "them as one node");
    })) << joined(up.caveats);
    const NetTrace down = net.trace_net("", "a", TraceDir::Down, 5, all_page()).get();
    EXPECT_EQ(hops(down), (std::vector<HopRow>{{"a", "x1", "n", "down"}}));
    // the trace from the top net notes the joined net it reaches
    EXPECT_TRUE(any_holds(down.caveats, "joins the nodes n, p")) << joined(down.caveats);
}

// The note of a trace lists the first 20 nodes of a joined net, as the other
// caveats of `.connect` do.
TEST(Connect, TraceNoteCapsTheNodes) {
    string text = "* t\n.subckt s p\n";
    for (int k = 0; k < 25; ++k) {
        const string n = std::to_string(k);
        text += ".connect p n" + n + "\nR" + n + " n" + n + " 0 1\n";
    }
    text += ".ends\nX1 a s\nR99 a 0 1\n";
    TempFolder folder;
    Net net = load_text(folder, "trace_cap", text);
    const NetTrace down = net.trace_net("", "a", TraceDir::Down, 5, all_page()).get();
    const auto note = std::find_if(down.caveats.begin(), down.caveats.end(),
                                   [](const string& c) { return contains(c, "by `.connect`"); });
    ASSERT_NE(note, down.caveats.end()) << joined(down.caveats);
    // 26 nodes: 20 named, then the count of the others
    const std::size_t start = note->find("joins the nodes ");
    ASSERT_NE(start, string::npos) << *note;
    const string rest = note->substr(start + 16);
    const string list = rest.substr(0, rest.find(" by `.connect`"));
    std::size_t parts = 1;
    for (std::size_t at = list.find(", "); at != string::npos; at = list.find(", ", at + 2)) {
        ++parts;
    }
    EXPECT_EQ(parts, 21u) << *note;
    EXPECT_TRUE(ends_with(list, ", and 6 more")) << *note;
}

TEST(Connect, TwoPortsJoined) {
    // HSPICE rejects the deck (`connect_two_ports`); the answer still joins
    TempFolder folder;
    Net net = load_text(folder, "two_ports",
                        "* t\n.subckt s p q\n.connect p q\nR1 p 0 1\nR2 q 0 1\n.ends\nX1 a b s\n");
    EXPECT_EQ(with_code(net, "connect_ports").size(), 1u);
    const NetInfo q = info(net, "x1", "q");
    EXPECT_EQ(q.net, "p");
    EXPECT_EQ(q.total, 2u);
    const std::vector<string> c = connect_caveats(q.caveats);
    ASSERT_GE(c.size(), 2u);
    EXPECT_TRUE(contains(c[1], "It joins 2 ports of `s`, and HSPICE rejects such a definition "
                               "(diagnostic `connect_ports`)"))
        << joined(q.caveats);
    // up from the joined net: both ports, to both nets of the parent
    const NetTrace up = net.trace_net("x1", "p", TraceDir::Up, 1, all_page()).get();
    EXPECT_EQ(hops(up), (std::vector<HopRow>{{"p", "", "a", "up"}, {"p", "", "b", "up"}}));
}

TEST(Connect, HspiceReadsNoErrorWhereNoInstanceGoes) {
    // two ports joined, and ground replaced, in definitions that nothing calls
    TempFolder folder;
    Net net = load_text(folder, "spare",
                        "* t\n.subckt used a\nr1 a 0 1\n.ends\n"
                        ".subckt spare p q\n.connect p q\nr1 p q 1\n.ends\n"
                        ".subckt spare2 p\n.connect p 0\nr1 p 0 1\n.ends\n"
                        "x1 n1 used\n.end\n");
    EXPECT_TRUE(diags_of_level(net, DiagLevel::Error).empty()) << shown(all_diags(net));
    EXPECT_EQ(net.summary().expanded_note, "");
}

TEST(Connect, NamesThatNothingUses) {
    // a statement that names a node that no element line and no port of its
    // level uses joins nothing, with a Warning that names the first such
    // node, on either side (decks `connect_unused_node`,
    // `connect2_unused_first`); another statement does not make a name used
    // (`connect3_through_unused`), an `X` line does (`connect3_used_by_x`)
    TempFolder folder;
    Net net = load_text(folder, "unused",
                        "* t\n.subckt s p\nR1 p 0 1\n.ends\n.connect a zz\n.connect yy "
                        "a\n.connect p q\n"
                        ".connect zz b\n.connect a x\nR1 a 0 1\nR2 b 0 1\nX1 x s\n");
    std::vector<DiagnosticRow> unused = with_code(net, "connect_unused");
    ASSERT_EQ(unused.size(), 4u) << shown(unused);
    for (const DiagnosticRow& d : unused)
        EXPECT_EQ(d.level, "warning");
    EXPECT_EQ(unused[0].message,
              "`.connect a zz` at the top level names `zz`, which no element line and no port of "
              "this level uses: HSPICE ignores the statement (\"Node zz defined in .connect is "
              "invalid, the .connect ignored\", decks `connect_unused_node`, "
              "`connect2_unused_first`, `connect_global` of `scripts/hspice_kit/connect`). "
              "Answers join nothing");
    EXPECT_EQ(named_nodes(unused), (std::vector<string>{"zz", "yy", "p", "zz"}));
    // nothing joined but `a` and the node of the `X` line
    EXPECT_EQ(pins(info(net, "", "a")), (Pairs{{"r1", "1"}, {"x1", "p"}}));
    const NetInfo b = info(net, "", "b");
    EXPECT_EQ(pins(b), (Pairs{{"r2", "1"}}));
    EXPECT_TRUE(connect_caveats(b.caveats).empty()) << joined(b.caveats);
    // a name in no element line is not found
    for (const char* name : {"zz", "q"}) {
        EXPECT_TRUE(net.net_info("", name, NetView::Logical, all_page())
                        .failed_with(QueryError::Kind::NotFound))
            << name;
    }
    // in a subckt, a `.global` name that no element of the subckt uses
    // (decks `connect_global`, `connect_two_globals`)
    net = load_text(folder, "unused_global",
                    "* t\n.global vdd vss\n.subckt s p\n.connect n vdd\n.connect vdd vss\nR1 n p "
                    "1\n.ends\n"
                    "X1 a s\nV1 vdd 0 1\nR2 vss 0 1\n");
    EXPECT_EQ(named_nodes(with_code(net, "connect_unused")), (std::vector<string>{"vdd", "vdd"}));
    const NetInfo n = info(net, "x1", "n");
    EXPECT_FALSE(n.is_global);
    EXPECT_EQ(n.net, "n");
}

TEST(Connect, HierarchicalNameReadAsWritten) {
    // the manual forbids it: a warning, and the name is a node of this
    // level, as written
    TempFolder folder;
    Net net = load_text(folder, "hier_name",
                        "* t\n.subckt s p\nR1 p n 1\n.ends\n.connect a x1.n\nX1 a s\nR2 a 0 1\n");
    EXPECT_EQ(with_code(net, "connect_hier_name").size(), 1u);
    // no element line of the top level names `x1.n`: nothing joined (deck
    // `connect_hier_name`), and no other Warning
    EXPECT_TRUE(with_code(net, "connect_unused").empty());
    const NetInfo a = info(net, "", "a");
    EXPECT_EQ(pins(a), (Pairs{{"x1", "p"}, {"r2", "1"}}));
    EXPECT_TRUE(connect_caveats(a.caveats).empty()) << joined(a.caveats);
    // the net `n` of `x1` is not joined
    EXPECT_EQ(pins(info(net, "x1", "n")), (Pairs{{"r1", "2"}}));
}

TEST(Connect, IfBranchAndAlter) {
    TempFolder folder;
    Net net = load_text(folder, "if_alter",
                        "* t\n.if (1)\n.connect a b\n.endif\nR1 a 0 1\nR2 b 0 1\nR3 c 0 "
                        "1\n.alter\n.connect a c\n");
    const NetInfo a = info(net, "", "a");
    EXPECT_EQ(a.total, 2u);
    const string alter = "`.connect a c` of .alter #1 at main.sp:9 joins these nodes in the later "
                         "runs: this answer describes the first run";
    // the branch is taken: no caveat for it
    const std::vector<string> c = connect_caveats(a.caveats);
    ASSERT_EQ(c.size(), 2u) << joined(c);
    EXPECT_EQ(c[1], alter);
    // the `.alter` statement is not applied: `c` stays its own net
    const NetInfo cn = info(net, "", "c");
    EXPECT_EQ(cn.net, "c");
    EXPECT_EQ(cn.total, 1u);
    EXPECT_EQ(connect_caveats(cn.caveats), std::vector<string>{alter});
}

TEST(Connect, IfBranchesThatHspiceTakes) {
    // HSPICE applies a statement of the branch that it takes, and none of
    // another branch (decks `connect_if_true`, `connect_if_false`,
    // `connect2_if_false_used`)
    TempFolder folder;
    auto deck = [&](const string& name, const string& head) {
        return load_text(folder, name,
                         "* t\n.param p=0\n" + head + "R1 a 0 1\nR2 b 0 1\nR3 c 0 1\nR4 d 0 1\n");
    };
    for (const auto& [name, head, joined_node] : std::vector<std::tuple<string, string, string>>{
             {"if_true", ".if (p==0)\n.connect a b\n.endif\n", "b"},
             {"if_false", ".if (p>0)\n.connect a b\n.endif\n", ""},
             {"if_else", ".if (p>0)\n.connect a c\n.else\n.connect a b\n.endif\n", "b"},
             {"elseif",
              ".if (p>0)\n.connect a c\n.elseif ('p<1')\n.connect a b\n.else\n.connect a "
              "d\n.endif\n",
              "b"},
             {"nested",
              ".if (1)\n.if (p)\n.connect a c\n.else\n.connect a b\n.endif\n.else\n.connect a "
              "d\n.endif\n",
              "b"},
         }) {
        Net net = deck(name, head);
        for (const string node : {"b", "c", "d"}) {
            const string kept = node == joined_node ? "a" : node;
            const NetInfo i = info(net, "", node);
            EXPECT_EQ(i.net, kept) << name << ": " << node;
            EXPECT_FALSE(any_holds(i.caveats, "cannot evaluate"))
                << name << ": " << joined(i.caveats);
        }
        // the statement of a branch that is not taken gets no diagnostic
        for (const DiagnosticRow& d : all_diags(net)) {
            EXPECT_FALSE(starts_with(d.code, "connect")) << name << ": " << shown(d);
        }
    }
    // in a subckt, a condition that names a parameter is evaluated for each
    // instance (the engine's branches)
    Net net = load_text(folder, "if_subckt",
                        "* t\n.subckt s p w=1\n.if (w>0)\n.connect a b\n.endif\n.if "
                        "(0)\n.connect a c\n.endif\n"
                        "R1 a p 1\nR2 b 0 1\nR3 c 0 1\n.ends\nX1 x s\nX2 y s w=0\n");
    const NetInfo b = info(net, "x1", "b");
    EXPECT_EQ(b.net, "a");
    EXPECT_FALSE(any_holds(b.caveats, "`.if`")) << joined(b.caveats);
    EXPECT_EQ(info(net, "x1", "c").net, "c");
    EXPECT_EQ(info(net, "x2", "b").net, "b");
}

TEST(Connect, ThePinsOfAnElementNameTheJoinedNet) {
    TempFolder folder;
    Net net = load_text(folder, "element", "* t\n.connect a b\nR1 a b 1\nR2 b 0 1\n");
    const ElementInfo e = net.element_info("r2").get();
    ASSERT_EQ(e.pins.size(), 2u);
    EXPECT_EQ(e.pins[0].net, "b");
    EXPECT_EQ(e.pins[0].joined_net, "a");
    EXPECT_EQ(e.pins[1].joined_net, "");
    ASSERT_FALSE(e.caveats.empty());
    EXPECT_EQ(no_dirs(e.caveats.back()),
              "`.connect` joins nodes of `R2` to other nodes, so HSPICE evaluates them as the "
              "nodes it keeps: 1 on `b` is on `a` (HSPICE keeps the first node of the first "
              "`.connect` statement of the net, measured: decks of `scripts/hspice_kit/connect`). "
              "`net` is the node as written; `joined_net` is the node that HSPICE keeps, and "
              "`net_info` gives one net for either name");
    const Json written = json(e);
    EXPECT_EQ(written["pins"][0]["joined_net"].string(), "a");
    EXPECT_FALSE(written["pins"][1].has("joined_net"));
    // the kept node itself is not moved
    const ElementInfo r1 = net.element_info("r1").get();
    ASSERT_EQ(r1.pins.size(), 2u);
    EXPECT_EQ(r1.pins[0].joined_net, "");
    EXPECT_EQ(r1.pins[1].joined_net, "a");
}

TEST(Connect, DspfAndConnectMeet) {
    // the DSPF nets are read first; a caveat says that both meet
    TempFolder folder;
    Net net = load_text(folder, "dspf",
                        at_first_ends(dspf_included_deck(), ".connect Y yy\nRL yy VSS 1k\n.ENDS"));
    const NetInfo y = info(net, "xi", "y");
    const Pairs y_pins = pins(y);
    EXPECT_NE(std::find(y_pins.begin(), y_pins.end(), std::make_pair(string("rl"), string("1"))),
              y_pins.end());
    EXPECT_NE(std::find(y.caveats.begin(), y.caveats.end(),
                        "`inv` has a DSPF and `.connect` joins nodes of this net: the answer reads "
                        "the DSPF nets first and then joins the `.connect` nodes (deck "
                        "`connect_dspf`)"),
              y.caveats.end())
        << joined(y.caveats);
    const NetInfo yy = info(net, "xi", "yy");
    EXPECT_EQ(yy.net, "Y");
    EXPECT_EQ(yy.total, y.total);
}

// A node that `.connect` names and that two blocks hold leads to both: the
// net is the same whichever of its nodes is asked (a node of the first block,
// of the second, or of the `.connect` statement).
TEST(Connect, SharedConnectNodeJoinsBothBlocks) {
    const string dspf = "*|DSPF 1.0\n*|DELIMITER :\n.SUBCKT cell P Q\n*|NET P 1e-15\n*|P (P I 0 "
                        "0 0)\n*|I (X1:A X1 A I 0 0 0)\nR1 P X1:A 1\n*|NET Q 1e-15\n*|P (Q I 0 0 "
                        "0)\n*|I (X1:A X1 A I 0 0 0)\nR2 Q X1:A 2\n* Instance Section\n.connect W "
                        "X1:A\nRW W 0 1\n.ENDS\n";
    const string main = "* t\n.include 'cell.dspf'\nxi p q cell\nr1 p 0 1\n.end\n";
    TempFolder folder;
    Net net = load(write_deck(folder, "shared_node", {{"main.sp", main}, {"cell.dspf", dspf}}));
    using Answer = std::tuple<string, Pairs, std::optional<std::uint64_t>>;
    std::vector<Answer> answers;
    for (const char* asked : {"P", "Q", "W", "X1:A"}) {
        const NetInfo n = info(net, "xi", asked);
        EXPECT_TRUE(
            std::any_of(n.caveats.begin(), n.caveats.end(),
                        [](const string& c) {
                            return starts_with(
                                c, "`.connect` joins nodes of the DSPF nets `P`, `Q` (1 R, 0 C)");
                        }))
            << asked << ": " << joined(n.caveats);
        answers.emplace_back(n.net, sorted(pins(n)), opt(n.has_parasitics, n.parasitics.r_count));
    }
    for (const Answer& a : answers)
        EXPECT_EQ(a, answers[0]);
    EXPECT_EQ(std::get<0>(answers[0]), "P");
}

// A node that only the lines of an included DSPF name is a node of the level:
// `.connect` joins it in every answer.
TEST(Connect, JoinsNodesThatOnlyTheDspfNames) {
    const string dspf = "*|DSPF 1.3\n*|DELIMITER :\n.subckt cell a z\n*|NET n1 1p\n"
                        "*|I (R1:2 R1 2 X 0 0 0)\n*|S (n1:1 0 0)\nR91 R1:2 n1:1 1\n"
                        "*|NET n2 1p\n*|I (R2:1 R2 1 X 0 0 0)\n*|S (n2:1 0 0)\n"
                        "R92 R2:1 n2:1 1\n* Instance Section\nR1 a R1:2 1k\nR2 R2:1 z 1k\n"
                        ".connect n2:1 R1:2\n.ends\n";
    const string main = "* t\n.include 'cell.dspf'\nx1 in out cell\nv1 in 0 1\n.end\n";
    TempFolder folder;
    Net net = load(write_deck(folder, "dspf_only", {{"main.sp", main}, {"cell.dspf", dspf}}));
    EXPECT_TRUE(with_code(net, "connect_unused").empty()) << shown(all_diags(net));
    const ElementInfo r1 = net.element_info("x1.r1").get();
    ASSERT_EQ(r1.pins.size(), 2u);
    EXPECT_EQ(r1.pins[1].net, "R1:2");
    EXPECT_EQ(r1.pins[1].joined_net, "n2:1");
    EXPECT_EQ(pins(info(net, "x1", "R1:2")), pins(info(net, "x1", "n2:1")));
}

// In a definition with an included DSPF, `joined_net` is the node that
// `.connect` keeps, and `net_info` gives one net, named by its block, for the
// node as written and for that node: what the caveat says.
TEST(Connect, JoinedNetInADspfDefinition) {
    TempFolder folder;
    Net net =
        load_text(folder, "dspf_joined_net",
                  at_first_ends(dspf_included_deck(), ".connect MN1:D yy\nRL yy VSS 1k\n.ENDS"));
    const ElementInfo e = net.element_info("xi.rl").get();
    ASSERT_FALSE(e.pins.empty());
    EXPECT_EQ(e.pins[0].joined_net, "MN1:D");
    EXPECT_TRUE(std::any_of(e.caveats.begin(), e.caveats.end(), [](const string& c) {
        return ends_with(c, "`joined_net` is the node that HSPICE keeps, and `net_info` gives one "
                            "net for either name");
    })) << joined(e.caveats);
    const NetInfo written = info(net, "xi", "yy");
    const NetInfo kept = info(net, "xi", "MN1:D");
    EXPECT_EQ(written.net, "Y");
    EXPECT_EQ(kept.net, "Y");
    EXPECT_EQ(pins(written), pins(kept));
}

TEST(Connect, TwoDspfNetsJoinedAnswerAlike) {
    // `.connect A Y` joins the nets of two `*|NET` blocks: every node of
    // either answers for one net, the first block in the file, with the pins
    // of both and a caveat that names the other block
    TempFolder folder;
    Net net =
        load_text(folder, "two_blocks", at_first_ends(dspf_included_deck(), ".connect A Y\n.ENDS"));
    const Pairs both = {{"mn1", "d"}, {"mn1", "g"}, {"mp1", "d"}, {"mp1", "g"}};
    for (const char* asked : {"A", "Y", "A:1", "mn1:d", "MP1:G"}) {
        const NetInfo n = info(net, "xi", asked);
        EXPECT_EQ(n.net, "A") << asked;
        EXPECT_EQ(sorted(pins(n)), both) << asked;
        EXPECT_TRUE(n.is_port) << asked;
        EXPECT_EQ(opt(n.has_parasitics, n.parasitics.r_count), 3u) << asked;
        EXPECT_TRUE(std::any_of(
            n.caveats.begin(), n.caveats.end(),
            [](const string& c) {
                return starts_with(c, "`.connect` joins nodes of the DSPF nets `A`, `Y` (2 R, 1 C) "
                                      "(their `*|NET` blocks in ");
            }))
            << asked << ": " << joined(n.caveats);
    }
    // the physical view of either block name: both blocks too
    for (const char* asked : {"A", "Y"}) {
        const NetInfo p = net.net_info("xi", asked, NetView::Physical, all_page()).get();
        EXPECT_EQ(p.net, "A") << asked;
        // the device pins and the parasitic R and C of both blocks
        EXPECT_EQ(p.total, 17u) << asked;
    }
}

TEST(Connect, TwoPortsJoinedClimbBoth) {
    // the walk up to the block of a net above goes through both ports that
    // `.connect` joins: `p1` and `p2` of `x1` are `a` and `b` of the top
    // level, and only `b` has a block
    TempFolder folder;
    Net net = load(write_deck(
        folder, "climb_both",
        {{"main.sp", "* t\n.option sim_dspf=\"top.dspf\"\n.subckt s p1 p2\n.connect p1 p2\nR1 p1 "
                     "0 1\n.ends\n"
                     "X1 a b s\nRa a 0 1\nRb b 0 1\n.end\n"},
         {"top.dspf", "*|DSPF 1.0\n*|DIVIDER /\n*|DELIMITER :\n*|NET b 1e-15\n*|P (b I 0 0 0)\n"
                      "R1 b b:1 5\nC1 b:1 0 1e-15\n"}}));
    for (const char* asked : {"p1", "p2"}) {
        const NetInfo i = info(net, "x1", asked);
        ASSERT_TRUE(i.has_parasitics) << asked;
        EXPECT_TRUE(i.parasitics.from_other_level) << asked;
        EXPECT_EQ(i.parasitics.dspf_net, "b") << asked;
        EXPECT_EQ(i.parasitics.dspf_scope, "") << asked;
    }
}

TEST(Connect, ABlockNamedForAJoinedPort) {
    // a `*|NET` block of a back-annotated file names a node that `.connect`
    // joins to a port: it is a net of the scope, as the port is, whichever
    // node is asked
    TempFolder folder;
    Net net = load(write_deck(
        folder, "joined_port_block",
        {{"main.sp", "* t\n.option sim_dspf=\"s s.dspf\"\n.subckt s p\n.connect q p\nRq q 0 "
                     "1\n.ends\n"
                     "X1 a s\nRa a 0 1\n.end\n"},
         {"s.dspf", "*|DSPF 1.0\n*|DIVIDER /\n*|DELIMITER :\n.SUBCKT s p\n*|NET q 1e-15\n"
                    "*|P (q I 0 0 0)\nR1 q q:1 5\nC1 q:1 0 1e-15\n.ENDS\n"}}));
    EXPECT_TRUE(with_code(net, "dspf_net_unmatched").empty());
    for (const char* asked : {"p", "q"}) {
        const NetInfo n = info(net, "x1", asked);
        EXPECT_TRUE(n.is_port) << asked;
        EXPECT_EQ(opt(n.has_parasitics, n.parasitics.r_count), 1u) << asked;
    }
}

TEST(Connect, EveryAnswerGivesTheAlterCaveats) {
    // `net_info`, `element_info` and `trace_net` give the caveats of the
    // `.alter` statements of the nets they answer for. A condition with no
    // value gives no statements (design.md decision "`.if`", diagnostic
    // `if_condition`), so `.connect a b` joins nothing there
    TempFolder folder;
    Net net = load_text(folder, "if_alter_all",
                        "* t\n.if (nothing>0)\n.connect a b\n.endif\nR1 a 0 1\nR2 b 0 1\nR3 c 0 "
                        "1\n.alter\n.connect a c\n");
    const std::vector<string> alter = {
        "`.connect a c` of .alter #1 at main.sp:9 joins these nodes in the later runs: this "
        "answer describes the first run"};
    const NetInfo a = info(net, "", "a");
    EXPECT_EQ(pins(a), (Pairs{{"r1", "1"}}));
    EXPECT_EQ(connect_caveats(a.caveats), alter);
    EXPECT_TRUE(connect_caveats(net.element_info("r2").get().caveats).empty());
    EXPECT_EQ(connect_caveats(net.element_info("r3").get().caveats), alter);
    const NetTrace t = net.trace_net("", "a", TraceDir::Both, 3, all_page()).get();
    EXPECT_EQ(connect_caveats(t.caveats), alter);
}

TEST(Connect, DenseAndSparseIndexJoinAlike) {
    // many pins for the names of the deck: the index is an array by name id;
    // few: a map. Both file the joined pins under the kept node, in line
    // order.
    string dense = "* t\n.connect a b\n.connect 0 c\n";
    const char* const first[] = {"a", "b", "c"};
    const char* const second[] = {"b", "c", "a"};
    for (int k = 0; k < 200; ++k) {
        dense += "R" + std::to_string(k) + " " + first[k % 3] + " " + second[k % 3] + " 1\n";
    }
    TempFolder folder;
    Net net = load_text(folder, "dense", dense);
    const NetInfo a = info(net, "", "b");
    EXPECT_EQ(a.net, "a");
    EXPECT_EQ(a.total, 267u);
    const NetInfo c = info(net, "", "c");
    EXPECT_TRUE(c.is_ground);
    EXPECT_EQ(c.total, 133u);
    std::vector<string> order;
    for (const Conn& conn : a.connections.items)
        order.push_back(conn.element);
    std::vector<string> in_line_order = order;
    std::stable_sort(in_line_order.begin(), in_line_order.end(),
                     [](const string& x, const string& y) {
                         return std::stoul(x.substr(1)) < std::stoul(y.substr(1));
                     });
    EXPECT_EQ(order, in_line_order);
    Net sparse = load_text(folder, "sparse",
                           "* t\n.connect a b\n.connect 0 c\nR0 a b 1\nR1 b c 1\nR2 c a 1\n");
    EXPECT_EQ(info(sparse, "", "b").total, 4u);
    EXPECT_EQ(info(sparse, "", "c").total, 2u);
}

// The probe decks of `scripts/hspice_kit/connect` load, and give the answers
// that its README lists under "netlist-db": those of HSPICE.
TEST(Connect, ProbeKitAnswers) {
    const string kit = repo("scripts/hspice_kit/connect");
    auto deck = [&](const string& name) { return load(kit + "/" + name + "/deck.sp"); };
    auto codes = [](const Net& net) {
        std::vector<string> out;
        for (const DiagnosticRow& d : all_diags(net)) {
            if (starts_with(d.code, "connect") || d.code == "unknown_command") {
                out.push_back(d.code);
            }
        }
        return out;
    };
    std::size_t decks = 0;
    for (const auto& entry : std::filesystem::directory_iterator(kit)) {
        if (!entry.is_directory()) continue;
        ++decks;
        EXPECT_TRUE(std::filesystem::is_regular_file(entry.path() / "deck.sp"))
            << entry.path().string();
    }
    EXPECT_EQ(decks, 42u);
    for (const auto& [name, asked, kept] : std::vector<std::tuple<string, string, string>>{
             {"connect_basic", "b", "a"},
             {"connect_chain", "c", "a"},
             {"connect_chain_rev", "a", "b"},
             {"connect_second_kept", "c", "a"},
             {"connect_first_replaced", "c", "a"},
             {"connect2_two_groups", "d", "a"},
             {"connect2_groups_rev", "c", "a"},
             {"connect2_group_sizes", "e", "a"},
             {"connect_repeated", "b", "a"},
             {"connect_ground_first", "n", "0"},
             {"connect3_ground_group_second", "b", "0"},
             {"connect_if_true", "b", "a"},
             {"connect_short_form", "b", "a"},
             {"connect2_con", "b", "a"},
             {"connect2_connec", "b", "a"},
             {"connect3_co", "b", "a"},
         }) {
        Net net = deck(name);
        EXPECT_EQ(info(net, "", asked).net, kept) << name;
        EXPECT_TRUE(codes(net).empty()) << name << ": " << joined(codes(net));
    }
    for (const auto& [name, scope, asked, kept] :
         std::vector<std::tuple<string, string, string, string>>{
             {"connect2_global_used", "x1", "vdd", "n"},
             {"connect3_global_joins_group", "x1", "vdd", "n"},
             {"connect3_global_first", "x1", "n", "vdd"},
             {"connect2_two_globals_used", "x1", "vss", "vdd"},
             {"connect2_two_globals_used", "", "vss", "vss"},
             {"connect_port_internal", "x1", "p", "n"},
             {"connect_subckt_twice", "x2", "p", "n"},
             {"connect_dspf", "xi", "yy", "Y"},
         }) {
        EXPECT_EQ(info(deck(name), scope, asked).net, kept) << name;
    }
    for (const auto& [name, code] : std::vector<std::pair<string, string>>{
             {"connect_same_node", "connect_same_node"},
             {"connect_case", "connect_same_node"},
             {"connect_two_ports", "connect_ports"},
             {"connect_hier_name", "connect_hier_name"},
             {"connect_one_name", "connect_form"},
             {"connect_three_names", "connect_form"},
             {"connect_key_value", "connect_form"},
             {"connect3_connects", "unknown_command"},
             {"connect_unused_node", "connect_unused"},
             {"connect2_unused_first", "connect_unused"},
             {"connect_global", "connect_unused"},
             {"connect_two_globals", "connect_unused"},
         }) {
        EXPECT_EQ(codes(deck(name)), std::vector<string>{code}) << name;
    }
    // nothing joined when a name is not used
    for (const auto& [name, scope, asked] : std::vector<std::tuple<string, string, string>>{
             {"connect_unused_node", "", "b"},
             {"connect2_unused_first", "", "b"},
             {"connect_global", "x1", "n"},
             {"connect_two_globals", "", "vss"},
             {"connect3_through_unused", "", "b"},
             {"connect_if_false", "", "b"},
         }) {
        const NetInfo i = info(deck(name), scope, asked);
        EXPECT_EQ(i.net, asked) << name;
        EXPECT_EQ(i.total, 1u) << name;
    }
    EXPECT_EQ(codes(deck("connect3_through_unused")),
              (std::vector<string>{"connect_unused", "connect_unused"}));
    EXPECT_EQ(info(deck("connect3_used_by_x"), "", "b").net, "a");
    // the branch that HSPICE takes, and not the other one
    Net if_else = deck("connect2_if_false_used");
    EXPECT_EQ(info(if_else, "", "b").net, "a");
    EXPECT_EQ(info(if_else, "", "c").net, "c");
    EXPECT_TRUE(codes(if_else).empty());
    // ground replaced: HSPICE rejects the deck; the answers read ground
    for (const string name : {"connect_ground_second", "connect3_ground_joins_group"}) {
        Net net = deck(name);
        EXPECT_EQ(codes(net), std::vector<string>{"connect_ground"}) << name;
        EXPECT_EQ(info(net, "", "a").is_ground, name != "connect_ground_second");
    }
    EXPECT_TRUE(info(deck("connect_ground_second"), "", "n").is_ground);
    // the `.alter` statement is not applied
    Net alter = deck("connect_alter");
    EXPECT_EQ(info(alter, "", "cc").total, 1u);
    EXPECT_EQ(info(alter, "", "1").net, "1");
}
