// Connectivity: `net_info` and `trace_net` on golden decks and on small ones.
#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <tuple>
#include <vector>

#include "query_kit.h"

using namespace query_kit;
using std::string;

namespace {

NetInfo info(const Net& net, const string& scope, const string& name) {
    const Reply<NetInfo> reply = net.net_info(scope, name, NetView::Logical, all_page());
    EXPECT_TRUE(reply.ok) << "net_info(" << scope << ", " << name << "): " << reply.error.message;
    return reply.answer;
}

const char* const kBuf = "* buffers\n"
                         ".subckt inv in out vdd vss\n"
                         "m1 out in vdd vdd pch w=2u l=0.1u\n"
                         "m2 out in vss vss nch w=1u l=0.1u\n"
                         ".ends\n"
                         ".subckt buf a y vdd vss\n"
                         "x1 a mid vdd vss inv\n"
                         "x2 mid y vdd vss inv\n"
                         ".ends\n"
                         "vdd vdd 0 1\n"
                         "xb1 n1 n2 vdd 0 buf\n"
                         "xb2 n2 n3 vdd 0 buf\n"
                         "rin n1 0 1k\n";

// Every field of each hop, in order
using HopRow = std::tuple<string, string, string, string, string, bool, std::uint32_t, bool>;
std::vector<HopRow> rows(const NetTrace& t) {
    std::vector<HopRow> out;
    for (const Hop& h : t.hops.items) {
        out.emplace_back(h.from_scope, h.from_net, h.via_instance, h.to_scope, h.to_net, h.up,
                         h.depth, h.connectivity_incomplete);
    }
    return out;
}

std::vector<string> to_scopes(const NetTrace& t) {
    std::vector<string> out;
    for (const Hop& h : t.hops.items)
        out.push_back(h.to_scope);
    return out;
}

bool has_pin(const Pairs& pins, const string& element, const string& role) {
    return std::find(pins.begin(), pins.end(), std::make_pair(element, role)) != pins.end();
}

std::vector<string> tail(const std::vector<string>& texts) {
    return texts.empty() ? texts : std::vector<string>(texts.begin() + 1, texts.end());
}

} // namespace

TEST(QueryNets, NetInfoInverter) {
    TempFolder folder;
    Net net = load_text(folder, "inverter", kBuf);
    const NetInfo out = info(net, "xb1.x1", "out");
    EXPECT_EQ(pins(out), (Pairs{{"m1", "d"}, {"m2", "d"}}));
    EXPECT_EQ(out.total, 2u);
    EXPECT_TRUE(out.is_port);
    EXPECT_EQ(out.scope, "xb1.x1");
    EXPECT_EQ(out.def, "inv");
    EXPECT_FALSE(out.connectivity_incomplete);
    // the source and the bulk of each MOSFET; `vdd` is a port here
    EXPECT_EQ(pins(info(net, "xb1.x1", "VDD")), (Pairs{{"m1", "s"}, {"m1", "b"}}));
    // an `X` line pin has the port name of the definition it binds to
    const NetInfo mid = info(net, "xb1", "mid");
    EXPECT_EQ(pins(mid), (Pairs{{"x1", "out"}, {"x2", "in"}}));
    EXPECT_FALSE(mid.is_port);
    ASSERT_FALSE(mid.connections.items.empty());
    EXPECT_EQ(mid.connections.items[0].callee, "inv");
    // the top level
    const NetInfo n2 = info(net, "", "n2");
    EXPECT_EQ(n2.def, "(top level)");
    EXPECT_EQ(pins(n2), (Pairs{{"xb1", "y"}, {"xb2", "a"}}));
    ASSERT_FALSE(n2.connections.items.empty());
    EXPECT_EQ(n2.connections.items[0].kind, "instance");
    EXPECT_EQ(pins(info(net, "", "n1")), (Pairs{{"xb1", "a"}, {"rin", "1"}}));
}

// The physical view has the node of each pin as its line writes it, also when
// the deck has no DSPF.
TEST(QueryNets, PhysicalViewOfALogicalNet) {
    TempFolder folder;
    Net net = load_text(folder, "physical", "* t\nr1 out 0 1k\nc1 in GND 1p\n");
    const NetInfo physical = net.net_info("", "0", NetView::Physical, all_page()).get();
    EXPECT_EQ(pins(physical), (Pairs{{"r1", "2"}, {"c1", "2"}}));
    ASSERT_EQ(physical.connections.items.size(), 2u);
    EXPECT_EQ(physical.connections.items[0].node, "0");
    EXPECT_EQ(physical.connections.items[1].node, "GND");
    for (const Conn& pin : info(net, "", "0").connections.items) EXPECT_EQ(pin.node, "");
}

// A line of a branch that is not taken has no pins.
TEST(QueryNets, PinsOfTheBranchTaken) {
    TempFolder folder;
    Net net = load_text(folder, "branch",
                        "* t\n.param fast=1\n.if (fast)\nr1 in out 1\n.else\nr2 in out 1\n.endif\n"
                        "v1 in 0 1\n");
    EXPECT_EQ(pins(info(net, "", "in")), (Pairs{{"r1", "1"}, {"v1", "1"}}));
}

TEST(QueryNets, TraceDownThroughPorts) {
    TempFolder folder;
    Net net = load_text(folder, "trace_down", kBuf);
    const NetTrace t = net.trace_net("", "n1", TraceDir::Down, 5, all_page()).get();
    using Row = std::tuple<string, string, string, string, std::uint32_t>;
    std::vector<Row> hops;
    for (const Hop& h : t.hops.items) {
        EXPECT_FALSE(h.up);
        hops.emplace_back(h.from_scope, h.from_net, h.to_scope, h.to_net, h.depth);
    }
    EXPECT_EQ(hops, (std::vector<Row>{{"", "n1", "xb1", "a", 1}, {"xb1", "a", "xb1.x1", "in", 2}}));
    ASSERT_FALSE(t.hops.items.empty());
    EXPECT_EQ(t.hops.items[0].via_instance, "xb1");
    EXPECT_FALSE(t.truncated);
    // the depth bounds the trace
    EXPECT_EQ(net.trace_net("", "n1", TraceDir::Down, 1, all_page()).get().hops.total, 1u);
    EXPECT_EQ(net.trace_net("", "n1", TraceDir::Down, 0, all_page()).get().hops.total, 0u);
    // a page of the steps
    const Paged<Hop> second =
        net.trace_net("", "n1", TraceDir::Down, 5, page_after(1, "1")).get().hops;
    ASSERT_EQ(second.items.size(), 1u);
    EXPECT_EQ(second.items[0].to_scope, "xb1.x1");
    EXPECT_EQ(second.total, 2u);
    EXPECT_FALSE(second.has_next);
    // a supply goes into every instance, one level per step
    const NetTrace vdd = net.trace_net("", "vdd", TraceDir::Down, 2, all_page()).get();
    EXPECT_EQ(to_scopes(vdd),
              (std::vector<string>{"xb1", "xb2", "xb1.x1", "xb1.x2", "xb2.x1", "xb2.x2"}));
}

// An `X` line inside an instance of the definition that it calls makes no
// instance (golden `hier_reentry`): a trace stops there.
TEST(QueryNets, TraceStopsAtReenteringLine) {
    TempFolder folder;
    Net net = load_text(folder, "trace_cycle",
                        "* t\n.subckt aa p\nxa p aa\nR1 p 0 1k\n.ends\nx1 n aa\nV1 n 0 1\n.end\n");
    const NetTrace t = net.trace_net("", "n", TraceDir::Down, 1000, all_page()).get();
    EXPECT_FALSE(t.truncated);
    EXPECT_EQ(t.hops.total, 1u);
    ASSERT_FALSE(t.hops.items.empty());
    EXPECT_EQ(t.hops.items[0].to_scope, "x1");
    EXPECT_TRUE(any_holds(t.caveats, "`x1.xa` calls subckt `aa` inside an instance of it"))
        << joined(t.caveats);
}

TEST(QueryNets, TraceUpFromPort) {
    TempFolder folder;
    Net net = load_text(folder, "trace_up", kBuf);
    const NetTrace t = net.trace_net("xb1.x1", "in", TraceDir::Up, 5, all_page()).get();
    using Row = std::tuple<string, string, string, string>;
    std::vector<Row> hops;
    for (const Hop& h : t.hops.items) {
        EXPECT_TRUE(h.up);
        hops.emplace_back(h.from_scope, h.from_net, h.to_scope, h.to_net);
    }
    EXPECT_EQ(hops, (std::vector<Row>{{"xb1.x1", "in", "xb1", "a"}, {"xb1", "a", "", "n1"}}));
    // nothing is above the top level, and a net that is not a port does not go up
    EXPECT_EQ(net.trace_net("", "n1", TraceDir::Up, 5, all_page()).get().hops.total, 0u);
    EXPECT_EQ(net.trace_net("xb1", "mid", TraceDir::Up, 5, all_page()).get().hops.total, 0u);
    // both ways: up to `n2` at the top, then down into `xb2`, never back
    const NetTrace both = net.trace_net("xb1.x2", "out", TraceDir::Both, 3, all_page()).get();
    using Way = std::tuple<string, string, string>;
    std::vector<Way> got;
    for (const Hop& h : both.hops.items) {
        got.emplace_back(h.up ? "up" : "down", h.to_scope, h.to_net);
    }
    EXPECT_EQ(got, (std::vector<Way>{{"up", "xb1", "y"}, {"up", "", "n2"}, {"down", "xb2", "a"}}));
}

TEST(QueryNets, GlobalAndGround) {
    // golden `ground_alias`: `0`, `gnd`, `gnd!`, `ground`, `GND` are one net
    Net net = load(repo("golden/cases/ground_alias/deck.sp"));
    for (const char* name : {"0", "gnd", "GND", "gnd!", "ground"}) {
        const NetInfo g = info(net, "", name);
        EXPECT_TRUE(g.is_ground) << name;
        EXPECT_EQ(g.net, name); // as it was asked for
        EXPECT_EQ(g.total, 6u) << name;
        EXPECT_TRUE(any_holds(g.caveats, "every level")) << name;
    }
    EXPECT_EQ(pins(info(net, "xg", "0")), (Pairs{{"rs", "2"}}));
    // ground is not traced through ports
    NetTrace t = net.trace_net("", "0", TraceDir::Both, 4, all_page()).get();
    EXPECT_EQ(t.hops.total, 0u);
    EXPECT_TRUE(any_holds(t.caveats, "ground")) << joined(t.caveats);
    // golden `global_net`: `.global vdd` is the same net inside `load`, which
    // has no `vdd` port; `vss` is not global
    net = load(repo("golden/cases/global_net/deck.sp"));
    const NetInfo inside = info(net, "x1", "vdd");
    EXPECT_TRUE(inside.is_global && !inside.is_port);
    EXPECT_EQ(pins(inside), (Pairs{{"rl", "1"}}));
    EXPECT_TRUE(any_holds(inside.caveats, "the same net at every level"));
    EXPECT_EQ(pins(info(net, "", "vdd")), (Pairs{{"vsup", "1"}}));
    const NetInfo vss = info(net, "x1", "vss");
    EXPECT_FALSE(vss.is_global);
    EXPECT_EQ(pins(vss), (Pairs{{"rv", "1"}}));
    t = net.trace_net("", "vdd", TraceDir::Down, 3, all_page()).get();
    EXPECT_EQ(t.hops.total, 0u);
    EXPECT_TRUE(any_holds(t.caveats, ".global"));
    // `a` of `x1` goes up to `n1`
    const NetTrace up = net.trace_net("x1", "a", TraceDir::Up, 1, all_page()).get();
    ASSERT_FALSE(up.hops.items.empty());
    EXPECT_EQ(up.hops.items[0].to_net, "n1");
}

// A trace up that comes to ground or to a `.global` net ends there.
TEST(QueryNets, TraceUpEndsAtANetOfEveryLevel) {
    TempFolder folder;
    Net net = load_text(folder, "up_to_global",
                        "* t\n.global vdd\n.subckt load p\nr1 p 0 1\n.ends\n"
                        "x1 vdd load\nx2 0 load\n");
    for (const auto& [scope, to, why] : std::vector<std::tuple<string, string, string>>{
             {"x1", "vdd", "is a `.global` net: one net at every"},
             {"x2", "0", "is ground: one net at every level"}}) {
        const NetTrace up = net.trace_net(scope, "p", TraceDir::Up, 5, all_page()).get();
        ASSERT_EQ(up.hops.items.size(), 1u) << scope;
        EXPECT_EQ(up.hops.items[0].to_net, to);
        EXPECT_TRUE(any_holds(up.caveats, why)) << joined(up.caveats);
    }
    // a `.global` net is a net of a scope that has no pin on it
    EXPECT_EQ(info(net, "x2", "vdd").total, 0u);
}

// E, F, G and H lines are read, so their pins are known; a line of a type
// that the engine does not read (here `T`) makes its nets incomplete.
// A `\` before a character that is no letter and no digit is not a part of a name (golden
// `name_backslash`, `name_escape_instance`): both spellings are one net and one instance.
TEST(QueryNets, ABackslashInAName) {
    TempFolder folder;
    Net net = load_text(folder, "backslash",
                        "* t\n.subckt s p\\[0\\]\nr\\[1\\] p[0] n\\[1\\] 1k\nr2 n[1] 0 1k\n.ends\n"
                        "x\\[1\\] a\\[1\\] s\nr1 a[1] 0 1k\nv1 A\\[1\\] 0 1\n");
    const Pairs top{{"x\\[1\\]", "p\\[0\\]"}, {"r1", "1"}, {"v1", "1"}};
    const Pairs inside{{"r\\[1\\]", "2"}, {"r2", "1"}};
    for (const char* name : {"a[1]", "a\\[1\\]"}) EXPECT_EQ(pins(info(net, "", name)), top);
    for (const char* scope : {"x[1]", "x\\[1\\]"}) {
        EXPECT_EQ(pins(info(net, scope, "n[1]")), inside);
        EXPECT_EQ(pins(info(net, scope, "n\\[1\\]")), inside);
        EXPECT_TRUE(info(net, scope, "p[0]").is_port);
    }
    EXPECT_EQ(pins(info(net, "", "x[1].n[1]")), inside);
    for (const char* path : {"x[1].r[1]", "X\\[1\\].R\\[1\\]"}) {
        EXPECT_EQ(net.resolve_element(path).get().path, "x[1].r[1]");
    }
}

TEST(QueryNets, UnknownLetterIncomplete) {
    TempFolder folder;
    Net net = load_text(folder, "unknown_letter",
                        "* t\nv1 in 0 1\nE1 out 0 in 0 2\nT1 out 0 in 0 z0=50 td=1n\nr1 out 0 "
                        "1k\nr2 x 0 1k\n"
                        ".subckt amp p q\nT2 q 0 p 0 z0=50 td=1n\n.ends\nxa x out amp\n");
    const NetInfo out = info(net, "", "out");
    EXPECT_TRUE(out.connectivity_incomplete);
    EXPECT_EQ(out.incomplete_due_to, std::vector<string>{"T1"});
    EXPECT_TRUE(info(net, "", "in").connectivity_incomplete);
    const NetInfo x = info(net, "", "x");
    EXPECT_TRUE(!x.connectivity_incomplete && x.incomplete_due_to.empty());
    // the pins of an E line are `n1`, `n2`, ..., and so are those of a type
    // that is not read
    EXPECT_TRUE(has_pin(pins(out), "e1", "n1"));
    EXPECT_TRUE(has_pin(pins(out), "t1", "n1"));
    // a trace that reaches it says so
    const NetTrace t = net.trace_net("", "x", TraceDir::Down, 2, all_page()).get();
    EXPECT_TRUE(t.connectivity_incomplete);
    EXPECT_EQ(t.incomplete_due_to, std::vector<string>{"xa.t2"});
    ASSERT_FALSE(t.hops.items.empty());
    EXPECT_TRUE(t.hops.items[0].connectivity_incomplete);
}

TEST(QueryNets, NetInfoPagesHighFanout) {
    string text = "* fanout\nv1 hub 0 1\n";
    for (int k = 0; k < 999; ++k) {
        text += "r" + std::to_string(k) + " hub n" + std::to_string(k) + " 1k\n";
    }
    TempFolder folder;
    Net net = load_text(folder, "fanout", text);
    const NetInfo p1 = net.net_info("", "hub", NetView::Logical).get();
    EXPECT_EQ(p1.total, 1000u);
    EXPECT_EQ(p1.connections.total, 1000u);
    EXPECT_EQ(p1.connections.items.size(), 50u);
    EXPECT_EQ(opt(p1.connections.has_next, p1.connections.next_cursor), "50");
    const NetInfo p2 =
        net.net_info("", "hub", NetView::Logical, page_after(50, p1.connections.next_cursor)).get();
    ASSERT_FALSE(p2.connections.items.empty());
    EXPECT_EQ(p2.connections.items[0].element, "r49");
    EXPECT_TRUE(net.net_info("", "hub", NetView::Logical, page_after(50, "x"))
                    .failed_with(QueryError::Kind::BadArgument));
    // a page of 0 gives the counts only
    const NetInfo none = net.net_info("", "hub", NetView::Logical, page_of_size(0)).get();
    EXPECT_TRUE(none.connections.items.empty());
    EXPECT_EQ(none.total, 1000u);
}

TEST(QueryNets, PortNamesFollowTheBinding) {
    // one `X` line binds to two nested definitions with other port names
    TempFolder folder;
    Net net = load_text(folder, "dynamic_ports",
                        "* t\n.subckt t a b\nxn a b only\n.ends\n"
                        ".subckt outer a b\n.subckt only p q\nro p q 5\n.ends\nxt a b t\n.ends\n"
                        ".subckt outer2 a b\n.subckt only u v\nro u v 6\n.ends\nxt a b t\n.ends\n"
                        "v1 1 0 1\nx1 1 0 outer\nx2 1 0 outer2\n");
    EXPECT_EQ(pins(info(net, "x1.xt", "a")), (Pairs{{"xn", "p"}}));
    EXPECT_EQ(pins(info(net, "x2.xt", "a")), (Pairs{{"xn", "u"}}));
    const NetTrace t = net.trace_net("x2", "a", TraceDir::Down, 2, all_page()).get();
    Pairs to;
    for (const Hop& h : t.hops.items)
        to.emplace_back(h.to_scope, h.to_net);
    EXPECT_EQ(to, (Pairs{{"x2.xt", "a"}, {"x2.xt.xn", "u"}}));
}

TEST(QueryNets, UnboundAndMismatchedXLines) {
    TempFolder folder;
    Net net = load_text(
        folder, "bad_x",
        "* t\n.subckt cell a b\nr1 a b 1\n.ends\nv1 n 0 1\nx1 n 0 m cell\nx2 n 0 nosuch\n");
    const NetInfo n = info(net, "", "n");
    EXPECT_EQ(pins(n), (Pairs{{"v1", "1"}, {"x1", "n1"}, {"x2", "n1"}}));
    EXPECT_TRUE(any_holds(n.caveats, "port_count_mismatch")) << joined(n.caveats);
    EXPECT_TRUE(any_holds(n.caveats, "unresolved_subckt")) << joined(n.caveats);
    const NetTrace t = net.trace_net("", "n", TraceDir::Down, 2, all_page()).get();
    EXPECT_EQ(t.hops.total, 0u);
    EXPECT_TRUE(any_holds(t.caveats, "port_count_mismatch"));
    EXPECT_TRUE(any_holds(t.caveats, "unresolved_subckt"));
}

TEST(QueryNets, NetNamesAndErrors) {
    TempFolder folder;
    Net net = load_text(folder, "names",
                        "* t\n.subckt cell a b\nr1 a b 1\n.ends\nv1 net<3> 0 1\nr2 net<3> a:b "
                        "1\nx1.n a:b 0 cell\nr3 x1.n 0 1\n");
    EXPECT_EQ(pins(info(net, "", "NET<3>")), (Pairs{{"v1", "1"}, {"r2", "1"}}));
    EXPECT_EQ(pins(info(net, "", "a:b")), (Pairs{{"r2", "2"}, {"x1.n", "a"}}));
    // a net name with a `.` is a plain name
    EXPECT_EQ(pins(info(net, "", "x1.n")), (Pairs{{"r3", "1"}}));
    const QueryError missing = net.net_info("", "net<4>", NetView::Logical, all_page()).err();
    EXPECT_EQ(missing.kind, QueryError::Kind::NotFound);
    EXPECT_NE(std::find(missing.suggestions.begin(), missing.suggestions.end(), "net<3>"),
              missing.suggestions.end())
        << joined(missing.suggestions);
    EXPECT_TRUE(net.net_info("", " ", NetView::Logical, all_page())
                    .failed_with(QueryError::Kind::BadArgument));
    // a device is not a scope
    const QueryError device = net.net_info("r2", "a", NetView::Logical, all_page()).err();
    EXPECT_EQ(device.kind, QueryError::Kind::BadArgument);
    EXPECT_TRUE(contains(device.message, "not a subckt instance")) << device.message;
    EXPECT_FALSE(net.net_info("x9", "a", NetView::Logical, all_page()).ok);
    // the instance `x1.n` is a scope
    EXPECT_EQ(pins(info(net, "x1.n", "a")), (Pairs{{"r1", "1"}}));
}

TEST(QueryNets, BareNetlistTopLevel) {
    TempFolder folder;
    Net net = load_text(folder, "bare",
                        ".subckt cell a b\nr1 a b 1\n.ends\n.subckt top p\nx1 p 0 cell\n.ends\n");
    EXPECT_TRUE(net.net_info("", "p", NetView::Logical, all_page())
                    .failed_with(QueryError::Kind::NotFound));
    EXPECT_EQ(net.trace_net("", "0", TraceDir::Down, 1, all_page()).get().hops.total, 0u);
}

TEST(QueryNets, TraceStopsAtItsStepLimit) {
    const int n = 100005;
    string text = "* t\n.subckt leaf a\nr1 a 0 1\n.ends\nv1 hub 0 1\n";
    for (int k = 0; k < n; ++k)
        text += "x" + std::to_string(k) + " hub leaf\n";
    TempFolder folder;
    Net net = load_text(folder, "step_limit", text);
    const NetTrace t = net.trace_net("", "hub", TraceDir::Down, 3).get();
    EXPECT_TRUE(t.truncated);
    EXPECT_EQ(t.hops.total, 100000u);
    EXPECT_EQ(t.hops.items.size(), 50u);
    EXPECT_TRUE(any_holds(t.caveats, "stopped"));
}

TEST(QueryNets, GoldenAngleNames) {
    // golden `node_angle_names`: HSPICE accepts `<` and `>` in node names and
    // in `.subckt` ports
    Net net = load(repo("golden/cases/node_angle_names/deck.sp"));
    EXPECT_EQ(pins(info(net, "", "a<0>")),
              (Pairs{{"r1", "2"}, {"r2", "1"}, {"r3", "1"}, {"x1", "d<1>"}}));
    EXPECT_EQ(pins(info(net, "", "b>c")), (Pairs{{"r3", "2"}, {"r4", "1"}}));
    EXPECT_EQ(pins(info(net, "x1", "D<1>")), (Pairs{{"rc", "1"}}));
    const NetTrace up = net.trace_net("x1", "d<1>", TraceDir::Up, 1, all_page()).get();
    ASSERT_FALSE(up.hops.items.empty());
    EXPECT_EQ(up.hops.items[0].to_net, "a<0>");
}

TEST(QueryNets, LinesWithoutTheirNodesMakeNetsIncomplete) {
    // The load gives an Error for a `DELAY` line and does not read its
    // controlling nodes: the nets of its definition can have pins that are not
    // listed
    TempFolder folder;
    Net net =
        load_text(folder, "delay",
                  "* delay\ng1 o1 0 delay in 0 td=1n\nv1 in 0 1\nvsense n2 0 0\nr1 o1 0 1\n.end\n");
    const NetInfo o1 = info(net, "", "o1");
    EXPECT_TRUE(o1.connectivity_incomplete);
    EXPECT_EQ(o1.incomplete_due_to, std::vector<string>{"g1"});
    EXPECT_EQ(pins(o1), (Pairs{{"g1", "n1"}, {"r1", "1"}}));
    EXPECT_TRUE(any_holds(o1.caveats, "a load error (`diagnostics`) that hides nodes of it"));
    EXPECT_TRUE(
        net.trace_net("", "in", TraceDir::Down, 3, all_page()).get().connectivity_incomplete);
    // a definition with no skipped line is not marked
    net = load_text(folder, "delay_sub",
                    "* t\n.subckt s a b\ng1 a 0 delay b 0 td=1n\n.ends\nx1 1 2 s\nr1 1 2 1\nv1 1 0 "
                    "1\n.end\n");
    EXPECT_FALSE(info(net, "", "1").connectivity_incomplete);
    EXPECT_TRUE(info(net, "x1", "a").connectivity_incomplete);
    // nor is one with a line whose nodes are read before its error
    net = load_text(folder, "value_error", "* t\nr1 a 0 1k 2k foo\nr2 a 0 1\n.end\n");
    EXPECT_EQ(pins(info(net, "", "a")), (Pairs{{"r1", "1"}, {"r2", "1"}}));
    EXPECT_FALSE(info(net, "", "a").connectivity_incomplete);
}

// An `X` line whose node count is not the port count makes no instance
// (golden NOTES `hier_port_dynamic`): its path is no scope.
TEST(QueryNets, MismatchedXLineIsNoScope) {
    TempFolder folder;
    Net net = load_text(folder, "mismatch_up",
                        "* t\n.subckt cell a b\nr1 a b 1\n.ends\nx2 n1 cell\nv1 n1 0 1\n.end\n");
    const QueryError err = net.trace_net("x2", "a", TraceDir::Up, 3, all_page()).err();
    EXPECT_EQ(err.kind, QueryError::Kind::BadArgument);
    EXPECT_TRUE(contains(err.message, "`x2` has 1 node, but subckt `cell` has 2 ports"))
        << err.message;
    const NetTrace down = net.trace_net("", "n1", TraceDir::Down, 3, all_page()).get();
    EXPECT_TRUE(down.hops.items.empty());
    EXPECT_TRUE(any_holds(down.caveats, "the trace stops there"));
}

// A port named as a `.global` net is the port: the net of the `X` line (the
// elaboration's rule, tests/decks/elab_nodes.sp)
TEST(QueryNets, PortThatIsGlobal) {
    TempFolder folder;
    Net net = load_text(folder, "port_global",
                        "* t\n.global vdd\n.subckt mid a b vdd\nr2 a vdd 1k\n.ends\nx1 n1 n2 n3 "
                        "mid\nvdd vdd 0 1\n.end\n");
    const NetInfo i = info(net, "x1", "vdd");
    EXPECT_TRUE(i.is_port && !i.is_global);
    const NetTrace up = net.trace_net("x1", "vdd", TraceDir::Up, 1, all_page()).get();
    ASSERT_FALSE(up.hops.items.empty());
    EXPECT_EQ(up.hops.items[0].to_net, "n3");
    const NetTrace down = net.trace_net("", "n3", TraceDir::Down, 1, all_page()).get();
    ASSERT_FALSE(down.hops.items.empty());
    EXPECT_EQ(down.hops.items[0].to_net, "vdd");
}

TEST(QueryNets, FullNodeNames) {
    Net net = load(repo("golden/cases/hier_counts/deck.sp"));
    const NetInfo local = info(net, "x1.xm1", "n1");
    for (const auto& [scope, name] : std::vector<std::pair<string, string>>{
             {"", "x1.xm1.n1"}, {"", " X1.XM1.N1 "}, {"x1", "xm1.n1"}}) {
        const NetInfo full = info(net, scope, name);
        EXPECT_EQ(full.scope, "x1.xm1");
        EXPECT_EQ(full.net, "n1");
        EXPECT_EQ(full.def, "mid");
        EXPECT_EQ(pins(full), pins(local));
        ASSERT_FALSE(full.caveats.empty());
        EXPECT_TRUE(contains(full.caveats[0], "read as an HSPICE full node name"))
            << joined(full.caveats);
        EXPECT_EQ(tail(full.caveats), local.caveats);
    }
    // a port of a deep instance
    const NetInfo port = info(net, "", "x1.xm1.xl1.a");
    EXPECT_EQ(port.scope, "x1.xm1.xl1");
    EXPECT_EQ(port.def, "leaf");
    EXPECT_TRUE(port.is_port);
    // a name of the scope as written is not split
    EXPECT_TRUE(info(net, "x1.xm1", "n1").caveats.empty());
    // the errors of the full-name reading
    const QueryError n9 = net.net_info("", "x1.xm1.n9", NetView::Logical, all_page()).err();
    EXPECT_EQ(n9.kind, QueryError::Kind::NotFound);
    EXPECT_EQ(n9.what, "net in `mid`");
    EXPECT_NE(std::find(n9.suggestions.begin(), n9.suggestions.end(), "n1"), n9.suggestions.end());
    EXPECT_TRUE(net.net_info("", "x1.xm9.n1", NetView::Logical, all_page())
                    .failed_with(QueryError::Kind::NotFound));
    const QueryError device = net.net_info("", "x1.rs1.n1", NetView::Logical, all_page()).err();
    EXPECT_EQ(device.kind, QueryError::Kind::BadArgument);
    EXPECT_TRUE(contains(device.message, "not a subckt instance")) << device.message;
    // a name with no instance part, or no net part, is not split
    for (const char* bad : {".n1", "x1."}) {
        const QueryError e = net.net_info("", bad, NetView::Logical, all_page()).err();
        EXPECT_EQ(e.kind, QueryError::Kind::NotFound) << bad;
        EXPECT_EQ(e.what, "net in `(top level)`") << bad;
    }
}

TEST(QueryNets, FullNodeNamesWithDottedInstances) {
    // instance names with a `.`: the path is found as HSPICE names the
    // instances (golden `hier_dotted_names`)
    Net net = load(repo("golden/cases/hier_dotted_names/deck.sp"));
    NetInfo i = info(net, "", "x0.xm.n.a");
    EXPECT_EQ(std::tie(i.scope, i.def), std::make_tuple("x0.xm.n", "cell3"));
    i = info(net, "", "x0.xm.a");
    EXPECT_EQ(std::tie(i.scope, i.def), std::make_tuple("x0.xm", "cell3"));
    i = info(net, "", "x0.n1");
    EXPECT_EQ(std::tie(i.scope, i.def), std::make_tuple("x0", "wrap"));
    EXPECT_EQ(pins(i), (Pairs{{"xq", "b"}, {"rq", "1"}}));
    i = info(net, "", "x0.aaa.b");
    EXPECT_EQ(std::tie(i.scope, i.def), std::make_tuple("x0.aaa", "cell"));
    // a net of the scope with a `.` in its name comes first
    TempFolder folder;
    net = load_text(folder, "full_names_literal",
                    "* t\n.subckt cell a b\nr1 a b 1\n.ends\nx1.n a 0 cell\nr3 x1.n 0 1\n");
    const NetInfo lit = info(net, "", "x1.n");
    EXPECT_EQ(pins(lit), (Pairs{{"r3", "1"}}));
    EXPECT_TRUE(lit.caveats.empty()) << joined(lit.caveats);
    i = info(net, "", "x1.n.b");
    EXPECT_EQ(i.scope, "x1.n");
    EXPECT_EQ(pins(i), (Pairs{{"r1", "2"}}));
}

TEST(QueryNets, TraceFromAFullNodeName) {
    Net net = load(repo("golden/cases/hier_counts/deck.sp"));
    const NetTrace t = net.trace_net("", "x1.xm1.xl1.a", TraceDir::Up, 3, all_page()).get();
    EXPECT_EQ(t.scope, "x1.xm1.xl1");
    EXPECT_EQ(t.net, "a");
    const NetTrace local = net.trace_net("x1.xm1.xl1", "a", TraceDir::Up, 3, all_page()).get();
    EXPECT_EQ(rows(t), rows(local));
    EXPECT_EQ(t.hops.total, local.hops.total);
    EXPECT_EQ(t.hops.has_next, local.hops.has_next);
    EXPECT_EQ(t.hops.next_cursor, local.hops.next_cursor);
    EXPECT_EQ(t.hops.total, 3u);
    ASSERT_EQ(t.hops.items.size(), 3u);
    EXPECT_EQ(t.hops.items[2].to_net, "1");
    ASSERT_FALSE(t.caveats.empty());
    EXPECT_TRUE(contains(t.caveats[0], "read as an HSPICE full node name")) << joined(t.caveats);
    EXPECT_EQ(tail(t.caveats), local.caveats);
    const NetTrace rel = net.trace_net("x1", "xm1.a", TraceDir::Down, 1, all_page()).get();
    EXPECT_EQ(rel.scope, "x1.xm1");
    EXPECT_EQ(rel.hops.total, 3u);
    EXPECT_FALSE(net.trace_net("", "x1.xm1.n9", TraceDir::Up, 3, all_page()).ok);
}

// Full node names with more than one reading (golden `node_dotted_*`)

TEST(QueryNets, FullNodeNameWithADotInTheNet) {
    // `x1.n.1` is the net `n.1` of `x1`: the deck has no instance `x1.n`
    Net net = load(repo("golden/cases/node_dotted_in_subckt/deck.sp"));
    const NetInfo i = info(net, "", "x1.n.1");
    EXPECT_EQ(i.scope, "x1");
    EXPECT_EQ(i.net, "n.1");
    ASSERT_EQ(i.caveats.size(), 1u) << joined(i.caveats);
    EXPECT_TRUE(contains(i.caveats[0], "net `n.1` of instance `x1`")) << joined(i.caveats);
    const NetTrace t = net.trace_net("", "x1.n.1", TraceDir::Up, 1, all_page()).get();
    ASSERT_FALSE(t.caveats.empty());
    EXPECT_TRUE(contains(t.caveats[0], "net `n.1` of instance `x1`")) << joined(t.caveats);
    // the errors come from the last-dot reading (no instance `x1.n`)
    const QueryError e = net.net_info("", "x1.n.9", NetView::Logical, all_page()).err();
    EXPECT_EQ(e.kind, QueryError::Kind::NotFound);
    EXPECT_EQ(e.what, "element");
    EXPECT_EQ(e.name, "x1.n");
}

TEST(QueryNets, NetsWithOneFullNameAreJoinedByHspice) {
    Net net = load(repo("golden/cases/node_dotted_collision/deck.sp"));
    // the top-level net written `x1.n`, and the net `n` of `x1`
    const NetInfo top = info(net, "", "x1.n");
    EXPECT_EQ(top.scope, "");
    ASSERT_FALSE(top.caveats.empty());
    EXPECT_TRUE(contains(top.caveats[0], "net `n` of instance `x1`") &&
                contains(top.caveats[0], "joins"))
        << joined(top.caveats);
    const NetInfo inner = info(net, "x1", "n");
    ASSERT_FALSE(inner.caveats.empty());
    EXPECT_TRUE(contains(inner.caveats[0], "net `x1.n` at the top level")) << joined(inner.caveats);
    const NetTrace t = net.trace_net("x1", "n", TraceDir::Up, 1, all_page()).get();
    EXPECT_TRUE(any_holds(t.caveats, "joins")) << joined(t.caveats);
    // two instances: `x1.n` (node `1`) and `x1` (node `n.1`)
    net = load(repo("golden/cases/node_dotted_two_splits_a/deck.sp"));
    const NetInfo i = info(net, "", "x1.n.1");
    EXPECT_EQ(std::tie(i.scope, i.net, i.def), std::make_tuple("x1.n", "1", "cella"));
    ASSERT_GE(i.caveats.size(), 2u);
    EXPECT_TRUE(contains(i.caveats[0], "read as an HSPICE full node name"));
    EXPECT_TRUE(contains(i.caveats[1], "net `n.1` of instance `x1`")) << joined(i.caveats);
    const NetInfo other = info(net, "x1", "n.1");
    ASSERT_FALSE(other.caveats.empty());
    EXPECT_TRUE(contains(other.caveats[0], "net `1` of instance `x1.n`")) << joined(other.caveats);
    // a net with no other reading has no such caveat
    Net plain = load(repo("golden/cases/hier_counts/deck.sp"));
    EXPECT_TRUE(info(plain, "x1.xm1", "n1").caveats.empty());
}

TEST(QueryNets, TraceIntoAnInstanceWhoseFullNameIsTaken) {
    // `x0.xq` is the top-level `X` line (cell3), which HSPICE creates first:
    // the `xq` line of `wrap` under `x0` does not get that name (golden
    // `hier_dotted_collision`)
    Net net = load(repo("golden/cases/hier_dotted_collision/deck.sp"));
    const NetTrace t = net.trace_net("", "1", TraceDir::Down, 2, all_page()).get();
    EXPECT_EQ(to_scopes(t), (std::vector<string>{"x0", "x0.xq", "x0.xq"}));
    std::vector<string> renamed;
    for (const string& c : t.caveats) {
        if (contains(c, "full name of another instance")) renamed.push_back(c);
    }
    ASSERT_EQ(renamed.size(), 1u) << joined(t.caveats);
    EXPECT_TRUE(contains(renamed[0], "`xq` in `wrap`")) << renamed[0];
    // no dotted `X` line names: no such caveat
    TempFolder folder;
    Net plain = load_text(folder, "trace_plain", kBuf);
    const NetTrace p = plain.trace_net("", "n1", TraceDir::Down, 5, all_page()).get();
    EXPECT_FALSE(any_holds(p.caveats, "another instance"));
}
