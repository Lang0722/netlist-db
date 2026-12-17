// The queries `net_info` and `trace_net`: the pins of a net and their roles,
// the nets that are one net at every level, full node names, `.connect`, and
// where a trace goes and stops. (answers.py keeps the answers on every deck.)
#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "query/net_info.h"
#include "query/session.h"
#include "query/trace_net.h"
#include "temp_folder.h"

using namespace spice::query;
using std::string;
using std::string_view;

namespace {

std::unique_ptr<Session> load_text(const string& text) {
    TempFolder folder;
    LoadOptions options;
    options.path = folder.write("main.sp", text).string();
    LoadError error;
    std::unique_ptr<Session> session = Session::load(options, error);
    EXPECT_NE(session, nullptr);
    return session;
}

// A buffer of two inverters at the top level
const char* const kBufferDeck = R"(* a buffer
.global vdd
.subckt inv in out
mp out in vdd vdd pch
mn out in 0 0 nch
.ends
.subckt buf a y
x1 a mid inv
x2 mid y inv
.ends
xb in out buf
r1 out 0 1k
c1 in GND 1p
.end
)";

bool contains(string_view text, string_view part) { return text.find(part) != string_view::npos; }

bool has_caveat(const std::vector<string>& caveats, string_view part) {
    for (const string& caveat : caveats) {
        if (contains(caveat, part)) return true;
    }
    return false;
}

// The answer of `net_info` for every pin (it must have one)
NetInfo info(const Session& db, string_view scope_path, string_view net,
             NetView view = NetView::Logical) {
    NetInfo answer;
    QueryError error;
    Page all;
    all.limit = 1000;
    EXPECT_TRUE(net_info(db, scope_path, net, view, all, answer, error));
    return answer;
}

// The error of `net_info` (it must fail)
QueryError info_error(const Session& db, string_view scope_path, string_view net) {
    NetInfo answer;
    QueryError error;
    EXPECT_FALSE(net_info(db, scope_path, net, NetView::Logical, Page{}, answer, error));
    return error;
}

// The answer of `trace_net` with every step (it must have one)
NetTrace trace(const Session& db, string_view scope_path, string_view net, TraceDir direction,
               std::uint32_t depth) {
    NetTrace answer;
    QueryError error;
    Page all;
    all.limit = 1000;
    EXPECT_TRUE(trace_net(db, scope_path, net, direction, depth, all, answer, error));
    return answer;
}

// "element.pin_role" of each pin of `answer`, in order
std::vector<string> pins(const NetInfo& answer) {
    std::vector<string> listed;
    for (const Conn& conn : answer.connections.items) {
        listed.push_back(conn.element + "." + conn.pin_role);
    }
    return listed;
}

// "from_scope:from_net > to_scope:to_net" of each step of `answer`, in
// order
std::vector<string> steps(const NetTrace& answer) {
    std::vector<string> listed;
    for (const Hop& hop : answer.hops.items) {
        listed.push_back(hop.from_scope + ":" + hop.from_net + " > " + hop.to_scope + ":" +
                         hop.to_net);
    }
    return listed;
}

std::vector<string> list(std::vector<string> items) { return items; }

} // namespace

TEST(NetInfo, PinsOfANetHaveTheirRoles) {
    const auto db = load_text(kBufferDeck);
    const NetInfo out = info(*db, "", "OUT");
    EXPECT_EQ(out.scope, "");
    EXPECT_EQ(out.def, "(top level)");
    EXPECT_EQ(out.net, "out");
    EXPECT_EQ(out.total, 2U);
    // an X line has the port names of the definition that it binds to
    ASSERT_EQ(pins(out), list({"xb.y", "r1.1"}));
    EXPECT_EQ(out.connections.items[0].kind, "instance");
    EXPECT_EQ(out.connections.items[0].callee, "buf");
    EXPECT_EQ(out.connections.items[0].node, "");
    EXPECT_TRUE(out.caveats.empty());

    const NetInfo mid = info(*db, "XB", "mid");
    EXPECT_EQ(mid.scope, "xb");
    EXPECT_EQ(mid.def, "buf");
    EXPECT_EQ(pins(mid), list({"x1.out", "x2.in"}));
    EXPECT_FALSE(mid.is_port);
    EXPECT_TRUE(info(*db, "xb", "a").is_port);

    const NetInfo in = info(*db, "xb.x1", "in");
    EXPECT_EQ(pins(in), list({"mp.g", "mn.g"}));
}

TEST(NetInfo, PhysicalViewNamesTheNodeOfEachPin) {
    const auto db = load_text(kBufferDeck);
    const NetInfo ground = info(*db, "", "0", NetView::Physical);
    ASSERT_EQ(pins(ground), list({"r1.2", "c1.2"}));
    EXPECT_EQ(ground.connections.items[0].node, "0");
    EXPECT_EQ(ground.connections.items[1].node, "GND");
}

TEST(NetInfo, GroundAndGlobalNamesAreOneNetAtEveryLevel) {
    const auto db = load_text(kBufferDeck);
    // every name of ground is one net, shown as it was asked
    const NetInfo ground = info(*db, "", "gnd!");
    EXPECT_TRUE(ground.is_ground);
    EXPECT_EQ(ground.net, "gnd!");
    EXPECT_EQ(ground.total, 2U);
    EXPECT_TRUE(has_caveat(ground.caveats, "one net at every level (golden `ground_alias`)"));

    const NetInfo vdd = info(*db, "xb.x2", "VDD");
    EXPECT_TRUE(vdd.is_global);
    EXPECT_FALSE(vdd.is_port);
    EXPECT_EQ(pins(vdd), list({"mp.s", "mp.b"}));
    EXPECT_TRUE(has_caveat(vdd.caveats, "`vdd` is a `.global` net"));
    // a `.global` name is a net of a scope that has no pin on it
    EXPECT_EQ(info(*db, "xb", "vdd").total, 0U);
}

TEST(NetInfo, NameThatAScopeDoesNotHave) {
    const auto db = load_text(kBufferDeck);
    const QueryError error = info_error(*db, "xb", "mud");
    EXPECT_EQ(error.kind, QueryError::Kind::NotFound);
    EXPECT_TRUE(contains(error.message, "net in `buf`"));
    EXPECT_EQ(error.suggestions, list({"mid"}));
    EXPECT_EQ(info_error(*db, "", " ").kind, QueryError::Kind::BadArgument);
    // a device has no nets
    EXPECT_TRUE(contains(info_error(*db, "r1", "out").message, "not a subckt instance"));
}

TEST(NetInfo, FullNodeNameIsReadBelowTheScope) {
    const auto db = load_text(kBufferDeck);
    const NetInfo mid = info(*db, "", "xb.mid");
    EXPECT_EQ(mid.scope, "xb");
    EXPECT_EQ(mid.net, "mid");
    ASSERT_FALSE(mid.caveats.empty());
    EXPECT_TRUE(contains(mid.caveats[0], "`xb.mid` is read as an HSPICE full node name"));
    const NetInfo in = info(*db, "xb", "x2.in");
    EXPECT_EQ(in.scope, "xb.x2");
    // the error of a full name is the error of its reading
    EXPECT_TRUE(contains(info_error(*db, "", "xb.mud").message, "net in `buf`"));

    // a net written with the full name of another net is one node in HSPICE
    const auto both = load_text(R"(* one full name, two nets
.subckt cell a
r1 a n 1
.ends
x1 in cell
r2 x1.n 0 1
.end
)");
    const NetInfo top = info(*both, "", "x1.n");
    EXPECT_EQ(top.scope, "");
    EXPECT_TRUE(has_caveat(top.caveats, "is also the full name of net `n` of instance `x1`"));
    EXPECT_TRUE(has_caveat(info(*both, "x1", "n").caveats, "of net `x1.n` at the top level"));
}

TEST(NetInfo, PinsInPages) {
    const auto db = load_text(kBufferDeck);
    NetInfo answer;
    QueryError error;
    Page page;
    page.limit = 1;
    EXPECT_TRUE(net_info(*db, "", "in", NetView::Logical, page, answer, error));
    EXPECT_EQ(pins(answer), list({"xb.a"}));
    EXPECT_EQ(answer.total, 2U);
    EXPECT_TRUE(answer.connections.has_next);
    page.has_cursor = true;
    page.cursor = answer.connections.next_cursor;
    EXPECT_TRUE(net_info(*db, "", "in", NetView::Logical, page, answer, error));
    EXPECT_EQ(pins(answer), list({"c1.1"}));
    EXPECT_FALSE(answer.connections.has_next);
    page.cursor = "x";
    EXPECT_FALSE(net_info(*db, "", "in", NetView::Logical, page, answer, error));
    EXPECT_EQ(error.kind, QueryError::Kind::BadArgument);
}

TEST(NetInfo, XLineWithNoPortNames) {
    const auto db = load_text(R"(* X lines that bind no port
.subckt cell a b
r1 a b 1
.ends
x1 n cell
x2 n n nosuch
y1 n 0
r1 n
.end
)");
    const NetInfo n = info(*db, "", "n");
    EXPECT_EQ(pins(n), list({"x1.n1", "x2.n1", "x2.n2", "y1.n1"}));
    EXPECT_TRUE(has_caveat(n.caveats, "`x1` has 1 nodes, but subckt `cell` has 2 ports"));
    EXPECT_TRUE(
        has_caveat(n.caveats, "`x2` calls subckt `nosuch`, which has no visible definition"));
    // a type with no reader, and a line that the load skipped
    EXPECT_TRUE(n.connectivity_incomplete);
    EXPECT_EQ(n.incomplete_due_to, list({"y1", "r1"}));
    EXPECT_TRUE(has_caveat(n.caveats, "1 element line of this definition was skipped"));
}

TEST(NetInfo, NodesThatConnectJoinsAreOneNet) {
    const auto db = load_text(R"(* .connect
r1 a 0 1
r2 b 0 1
r3 c 0 1
.connect a b
.end
)");
    const NetInfo b = info(*db, "", "b");
    EXPECT_EQ(b.net, "a");
    EXPECT_EQ(pins(b), list({"r1.1", "r2.1"}));
    ASSERT_FALSE(b.caveats.empty());
    EXPECT_TRUE(contains(b.caveats[0], "`b` is joined to `a` by `.connect`"));
    EXPECT_TRUE(has_caveat(b.caveats, "net `a` joins 2 nodes by `.connect`"));
    EXPECT_EQ(pins(info(*db, "", "a")), pins(b));
    EXPECT_TRUE(info(*db, "", "c").caveats.empty());
}

TEST(NetInfo, PortNamedAsAGlobalNetIsThePort) {
    const auto db = load_text(R"(* a port named as a global net
.global vdd
.subckt local_vdd in vdd
r1 in vdd 1
.ends
xl a vreg local_vdd
.end
)");
    const NetInfo vdd = info(*db, "xl", "vdd");
    EXPECT_TRUE(vdd.is_port);
    EXPECT_FALSE(vdd.is_global);
    EXPECT_EQ(pins(vdd), list({"r1.2"}));
    // so a trace goes through it
    EXPECT_EQ(steps(trace(*db, "", "vreg", TraceDir::Down, 5)), list({":vreg > xl:vdd"}));
    EXPECT_EQ(steps(trace(*db, "xl", "vdd", TraceDir::Up, 5)), list({"xl:vdd > :vreg"}));
}

TEST(NetInfo, LinesOfTheEngine) {
    const auto db = load_text(R"(* controlled sources, `.if` branches, a mismatched X line
.param fast=1
.subckt cell a b
r1 a b 1
.ends
e1 out 0 in 0 2
.if (fast)
r1 in out 1
.else
r2 in out 1
.endif
x1 in cell
.end
)");
    // an E line is read: its pins are known
    const NetInfo out = info(*db, "", "out");
    EXPECT_EQ(pins(out), list({"e1.n1", "r1.2"}));
    EXPECT_FALSE(out.connectivity_incomplete);
    // a line of a branch not taken is no element
    EXPECT_EQ(pins(info(*db, "", "in")), list({"e1.n3", "r1.1", "x1.n1"}));
    // an X line whose node count is not the port count makes no instance
    const QueryError error = info_error(*db, "x1", "a");
    EXPECT_EQ(error.kind, QueryError::Kind::BadArgument);
    EXPECT_TRUE(contains(error.message, "has 1 nodes, but subckt `cell` has 2 ports"));
}

TEST(TraceNet, GoesDownThroughPorts) {
    const auto db = load_text(kBufferDeck);
    const NetTrace down = trace(*db, "", "in", TraceDir::Down, 5);
    EXPECT_EQ(down.scope, "");
    EXPECT_EQ(down.net, "in");
    ASSERT_EQ(steps(down), list({":in > xb:a", "xb:a > xb.x1:in"}));
    const Hop& last = down.hops.items[1];
    EXPECT_EQ(last.via_instance, "xb.x1");
    EXPECT_FALSE(last.up);
    EXPECT_EQ(last.depth, 2U);
    EXPECT_FALSE(down.truncated);
    EXPECT_TRUE(down.caveats.empty());

    // the steps are counted from the start net
    EXPECT_EQ(steps(trace(*db, "", "in", TraceDir::Down, 1)), list({":in > xb:a"}));
    EXPECT_TRUE(steps(trace(*db, "", "in", TraceDir::Down, 0)).empty());
    // nothing is above the root
    EXPECT_TRUE(steps(trace(*db, "", "in", TraceDir::Up, 5)).empty());
    // a step up does not come back down to the start net
    EXPECT_EQ(steps(trace(*db, "xb", "y", TraceDir::Both, 5)),
              list({"xb:y > xb.x2:out", "xb:y > :out"}));
}

TEST(TraceNet, GoesUpAlongThePathOfItsScope) {
    const auto db = load_text(kBufferDeck);
    const NetTrace up = trace(*db, "xb.x2", "out", TraceDir::Up, 5);
    ASSERT_EQ(steps(up), list({"xb.x2:out > xb:y", "xb:y > :out"}));
    EXPECT_TRUE(up.hops.items[0].up);
    EXPECT_EQ(up.hops.items[0].via_instance, "xb.x2");

    // both ways from every net reached, the nearest first, each net once
    const NetTrace both = trace(*db, "xb", "mid", TraceDir::Both, 5);
    EXPECT_EQ(steps(both), list({"xb:mid > xb.x1:out", "xb:mid > xb.x2:in"}));
    const NetTrace from_port = trace(*db, "xb", "a", TraceDir::Both, 5);
    EXPECT_EQ(steps(from_port), list({"xb:a > xb.x1:in", "xb:a > :in"}));
}

TEST(TraceNet, StopsAtANetOfEveryLevel) {
    const auto db = load_text(R"(* a port on a .global net
.global vdd
.subckt load p
r1 p 0 1
.ends
x1 vdd load
x2 0 load
.end
)");
    const NetTrace from_global = trace(*db, "", "vdd", TraceDir::Down, 5);
    EXPECT_TRUE(steps(from_global).empty());
    EXPECT_TRUE(
        has_caveat(from_global.caveats, "`vdd` is a `.global` net: it is one net at every"));
    EXPECT_TRUE(has_caveat(trace(*db, "", "gnd", TraceDir::Down, 5).caveats, "`gnd` is ground"));

    const NetTrace to_global = trace(*db, "x1", "p", TraceDir::Up, 5);
    EXPECT_EQ(steps(to_global), list({"x1:p > :vdd"}));
    EXPECT_TRUE(
        has_caveat(to_global.caveats, "`vdd` in `` is a `.global` net: one net at every"));
    const NetTrace to_ground = trace(*db, "x2", "p", TraceDir::Up, 5);
    EXPECT_EQ(steps(to_ground), list({"x2:p > :0"}));
    EXPECT_TRUE(has_caveat(to_ground.caveats, "is ground: one net at every level"));
}

TEST(TraceNet, StopsWhereAnXLineBindsNoPort) {
    const auto db = load_text(R"(* X lines that bind no port
.subckt cell a b
r1 a b 1
.ends
x1 n cell
x2 n nosuch
y1 n 0
.end
)");
    const NetTrace down = trace(*db, "", "n", TraceDir::Down, 5);
    EXPECT_TRUE(steps(down).empty());
    EXPECT_TRUE(has_caveat(down.caveats, "`x1` has 1 nodes, but subckt `cell` has 2 ports"));
    EXPECT_TRUE(has_caveat(down.caveats, "`x2` calls subckt `nosuch`"));
    EXPECT_TRUE(down.connectivity_incomplete);
    EXPECT_EQ(down.incomplete_due_to, list({"y1"}));
}

TEST(TraceNet, StopsAtALineThatReentersItsDefinition) {
    const auto db = load_text(R"(* a subckt that calls itself
.subckt loop a
x1 a loop
.ends
x0 n loop
.end
)");
    // `x0.x1` is inside an instance of `loop`: the walk makes no instance of it
    const NetTrace down = trace(*db, "", "n", TraceDir::Down, 1000);
    EXPECT_EQ(steps(down), list({":n > x0:a"}));
    EXPECT_FALSE(down.truncated);
    EXPECT_TRUE(has_caveat(down.caveats, "`x0.x1` calls subckt `loop`, inside an instance of it"));
    // and a path through it is an error
    NetInfo answer;
    QueryError error;
    EXPECT_FALSE(net_info(*db, "x0.x1", "a", NetView::Logical, Page{}, answer, error));
    EXPECT_TRUE(contains(error.message, "inside an instance of it"));
}

TEST(TraceNet, FollowsTheNodesThatConnectJoins) {
    const auto db = load_text(R"(* a port joined to an inner node
.subckt leaf p
r1 p 0 1
.ends
.subckt cell a
x1 inner leaf
.connect a inner
.ends
x0 n cell
.end
)");
    const NetTrace down = trace(*db, "", "n", TraceDir::Down, 5);
    EXPECT_EQ(steps(down), list({":n > x0:a", "x0:a > x0.x1:p"}));
    EXPECT_TRUE(has_caveat(down.caveats, "`a` in `x0` joins the nodes a, inner by `.connect`"));
}

TEST(TraceNet, StepsInPages) {
    const auto db = load_text(kBufferDeck);
    NetTrace answer;
    QueryError error;
    Page page;
    page.limit = 1;
    page.has_cursor = true;
    page.cursor = "1";
    EXPECT_TRUE(trace_net(*db, "", "in", TraceDir::Down, 5, page, answer, error));
    EXPECT_EQ(steps(answer), list({"xb:a > xb.x1:in"}));
    EXPECT_EQ(answer.hops.total, 2U);
    EXPECT_FALSE(answer.hops.has_next);
    // the start net can be a full node name
    EXPECT_TRUE(trace_net(*db, "", "xb.mid", TraceDir::Down, 5, Page{}, answer, error));
    EXPECT_EQ(answer.scope, "xb");
    EXPECT_EQ(steps(answer), list({"xb:mid > xb.x1:out", "xb:mid > xb.x2:in"}));
    EXPECT_FALSE(trace_net(*db, "", "mud", TraceDir::Down, 5, Page{}, answer, error));
    EXPECT_EQ(error.kind, QueryError::Kind::NotFound);
}
