// Tests of the queries `net_info` and `trace_net`: the pins of a net and
// their roles, the nets that are one net at every level, the names that a
// scope does not have, full node names, the nodes that `.connect` joins,
// and where a trace goes and stops.
//
// The answers on every deck of the repository are compared with those of
// the Rust engine (see answers.py).
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include "check.h"
#include "query/load.h"
#include "query/nets/net_info.h"
#include "query/nets/trace_net.h"

namespace {

namespace fs = std::filesystem;
using namespace spice::query;
using std::string;
using std::string_view;

// ------------------------------------------------------------------ decks

// Loads `text` as the deck of the test `name` (in a temporary folder,
// which is removed after the load)
Database load_text(const string& name, const string& text) {
    const fs::path dir = fs::temp_directory_path() / ("spice_nets_tests_" + name);
    fs::remove_all(dir);
    fs::create_directories(dir);
    LoadOptions options;
    options.path = (dir / "main.sp").string();
    std::ofstream(options.path, std::ios::binary) << text;
    Database db;
    LoadError error;
    CHECK(load(options, db, error));
    fs::remove_all(dir);
    return db;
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

// ---------------------------------------------------------------- answers

bool contains(string_view text, string_view part) { return text.find(part) != string_view::npos; }

// True when one of `caveats` holds `part`
bool has_caveat(const std::vector<string>& caveats, string_view part) {
    for (const string& caveat : caveats) {
        if (contains(caveat, part)) return true;
    }
    return false;
}

// The answer of `net_info` for every pin (it must have one)
NetInfo info(const Database& db, string_view scope_path, string_view net,
             NetView view = NetView::Logical) {
    NetInfo answer;
    QueryError error;
    Page all;
    all.limit = 1000;
    CHECK(net_info(db, scope_path, net, view, all, answer, error));
    return answer;
}

// The error of `net_info` (it must fail)
QueryError info_error(const Database& db, string_view scope_path, string_view net) {
    NetInfo answer;
    QueryError error;
    CHECK(!net_info(db, scope_path, net, NetView::Logical, Page{}, answer, error));
    return error;
}

// The answer of `trace_net` with every step (it must have one)
NetTrace trace(const Database& db, string_view scope_path, string_view net, TraceDir direction,
               std::uint32_t depth) {
    NetTrace answer;
    QueryError error;
    Page all;
    all.limit = 1000;
    CHECK(trace_net(db, scope_path, net, direction, depth, all, answer, error));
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

// ---------------------------------------------------------------- net_info

void test_pins_of_a_net_have_their_roles() {
    const Database db = load_text("roles", kBufferDeck);
    const NetInfo out = info(db, "", "OUT");
    CHECK(out.scope == "");
    CHECK(out.def == "(top level)");
    CHECK(out.net == "out");
    CHECK(out.total == 2U);
    // an X line has the port names of the definition that it binds to
    CHECK(pins(out) == list({"xb.y", "r1.1"}));
    CHECK(out.connections.items[0].kind == "instance");
    CHECK(out.connections.items[0].callee == "buf");
    CHECK(out.connections.items[0].node == "");
    CHECK(out.caveats.empty());

    const NetInfo mid = info(db, "XB", "mid");
    CHECK(mid.scope == "xb");
    CHECK(mid.def == "buf");
    CHECK(pins(mid) == list({"x1.out", "x2.in"}));
    CHECK(!mid.is_port);
    CHECK(info(db, "xb", "a").is_port);

    const NetInfo in = info(db, "xb.x1", "in");
    CHECK(pins(in) == list({"mp.g", "mn.g"}));
}

void test_physical_view_names_the_node_of_each_pin() {
    const Database db = load_text("physical", kBufferDeck);
    const NetInfo ground = info(db, "", "0", NetView::Physical);
    CHECK(pins(ground) == list({"r1.2", "c1.2"}));
    CHECK(ground.connections.items[0].node == "0");
    CHECK(ground.connections.items[1].node == "GND");
}

void test_ground_and_global_names_are_one_net_at_every_level() {
    const Database db = load_text("every_level", kBufferDeck);
    // every name of ground is one net, shown as it was asked
    const NetInfo ground = info(db, "", "gnd!");
    CHECK(ground.is_ground);
    CHECK(ground.net == "gnd!");
    CHECK(ground.total == 2U);
    CHECK(has_caveat(ground.caveats, "one net at every level (golden `ground_alias`)"));

    const NetInfo vdd = info(db, "xb.x2", "VDD");
    CHECK(vdd.is_global);
    CHECK(!vdd.is_port);
    CHECK(pins(vdd) == list({"mp.s", "mp.b"}));
    CHECK(has_caveat(vdd.caveats, "`vdd` is a `.global` net"));
    // a `.global` name is a net of a scope that has no pin on it
    CHECK(info(db, "xb", "vdd").total == 0U);
}

void test_name_that_a_scope_does_not_have() {
    const Database db = load_text("no_such_net", kBufferDeck);
    const QueryError error = info_error(db, "xb", "mud");
    CHECK(error.kind == QueryError::Kind::NotFound);
    CHECK(contains(error.message, "net in `buf`"));
    CHECK(error.suggestions == list({"mid"}));
    CHECK(info_error(db, "", " ").kind == QueryError::Kind::BadArgument);
    // a device has no nets
    CHECK(contains(info_error(db, "r1", "out").message, "not a subckt instance"));
}

void test_full_node_name_is_read_below_the_scope() {
    const Database db = load_text("full_name", kBufferDeck);
    const NetInfo mid = info(db, "", "xb.mid");
    CHECK(mid.scope == "xb");
    CHECK(mid.net == "mid");
    CHECK(contains(mid.caveats[0], "`xb.mid` is read as an HSPICE full node name"));
    const NetInfo in = info(db, "xb", "x2.in");
    CHECK(in.scope == "xb.x2");
    // the error of a full name is the error of its reading
    CHECK(contains(info_error(db, "", "xb.mud").message, "net in `buf`"));

    // a net written with the full name of another net is one node in HSPICE
    const Database both = load_text("full_name_twice", R"(* one full name, two nets
.subckt cell a
r1 a n 1
.ends
x1 in cell
r2 x1.n 0 1
.end
)");
    const NetInfo top = info(both, "", "x1.n");
    CHECK(top.scope == "");
    CHECK(has_caveat(top.caveats, "is also the full name of net `n` of instance `x1`"));
    CHECK(has_caveat(info(both, "x1", "n").caveats, "of net `x1.n` at the top level"));
}

void test_pins_in_pages() {
    const Database db = load_text("pages", kBufferDeck);
    NetInfo answer;
    QueryError error;
    Page page;
    page.limit = 1;
    CHECK(net_info(db, "", "in", NetView::Logical, page, answer, error));
    CHECK(pins(answer) == list({"xb.a"}));
    CHECK(answer.total == 2U);
    CHECK(answer.connections.has_next);
    page.has_cursor = true;
    page.cursor = answer.connections.next_cursor;
    CHECK(net_info(db, "", "in", NetView::Logical, page, answer, error));
    CHECK(pins(answer) == list({"c1.1"}));
    CHECK(!answer.connections.has_next);
    page.cursor = "x";
    CHECK(!net_info(db, "", "in", NetView::Logical, page, answer, error));
    CHECK(error.kind == QueryError::Kind::BadArgument);
}

void test_x_line_with_no_port_names() {
    const Database db = load_text("no_port_names", R"(* X lines that bind no port
.subckt cell a b
r1 a b 1
.ends
x1 n cell
x2 n n nosuch
y1 n 0
r1 n
.end
)");
    const NetInfo n = info(db, "", "n");
    CHECK(pins(n) == list({"x1.n1", "x2.n1", "x2.n2", "y1.n1"}));
    CHECK(has_caveat(n.caveats, "`x1` has 1 nodes, but subckt `cell` has 2 ports"));
    CHECK(has_caveat(n.caveats, "`x2` calls subckt `nosuch`, which has no visible definition"));
    // a type with no reader, and a line that the load skipped
    CHECK(n.connectivity_incomplete);
    CHECK(n.incomplete_due_to == list({"y1", "r1"}));
    CHECK(has_caveat(n.caveats, "1 element line of this definition was skipped"));
}

void test_nodes_that_connect_joins_are_one_net() {
    const Database db = load_text("connect", R"(* .connect
r1 a 0 1
r2 b 0 1
r3 c 0 1
.connect a b
.end
)");
    const NetInfo b = info(db, "", "b");
    CHECK(b.net == "a");
    CHECK(pins(b) == list({"r1.1", "r2.1"}));
    CHECK(contains(b.caveats[0], "`b` is joined to `a` by `.connect`"));
    CHECK(has_caveat(b.caveats, "net `a` joins 2 nodes by `.connect`"));
    CHECK(pins(info(db, "", "a")) == pins(b));
    CHECK(info(db, "", "c").caveats.empty());
}

// --------------------------------------------------------------- trace_net

void test_trace_goes_down_through_ports() {
    const Database db = load_text("down", kBufferDeck);
    const NetTrace down = trace(db, "", "in", TraceDir::Down, 5);
    CHECK(down.scope == "");
    CHECK(down.net == "in");
    CHECK(steps(down) == list({":in > xb:a", "xb:a > xb.x1:in"}));
    const Hop& last = down.hops.items[1];
    CHECK(last.via_instance == "xb.x1");
    CHECK(!last.up);
    CHECK(last.depth == 2U);
    CHECK(!down.truncated);
    CHECK(down.caveats.empty());

    // the steps are counted from the start net
    CHECK(steps(trace(db, "", "in", TraceDir::Down, 1)) == list({":in > xb:a"}));
    CHECK(steps(trace(db, "", "in", TraceDir::Down, 0)).empty());
    // nothing is above the root
    CHECK(steps(trace(db, "", "in", TraceDir::Up, 5)).empty());
}

void test_trace_goes_up_along_the_path_of_its_scope() {
    const Database db = load_text("up", kBufferDeck);
    const NetTrace up = trace(db, "xb.x2", "out", TraceDir::Up, 5);
    CHECK(steps(up) == list({"xb.x2:out > xb:y", "xb:y > :out"}));
    CHECK(up.hops.items[0].up);
    CHECK(up.hops.items[0].via_instance == "xb.x2");

    // both ways from every net reached, the nearest first, each net once
    const NetTrace both = trace(db, "xb", "mid", TraceDir::Both, 5);
    CHECK(steps(both) == list({"xb:mid > xb.x1:out", "xb:mid > xb.x2:in"}));
    const NetTrace from_port = trace(db, "xb", "a", TraceDir::Both, 5);
    CHECK(steps(from_port) == list({"xb:a > xb.x1:in", "xb:a > :in"}));
}

void test_trace_stops_at_a_net_of_every_level() {
    const Database db = load_text("stops", R"(* a port on a .global net
.global vdd
.subckt load p
r1 p 0 1
.ends
x1 vdd load
x2 0 load
.end
)");
    const NetTrace from_global = trace(db, "", "vdd", TraceDir::Down, 5);
    CHECK(steps(from_global).empty());
    CHECK(has_caveat(from_global.caveats, "`vdd` is a `.global` net: it is one net at every"));
    CHECK(has_caveat(trace(db, "", "gnd", TraceDir::Down, 5).caveats, "`gnd` is ground"));

    const NetTrace to_global = trace(db, "x1", "p", TraceDir::Up, 5);
    CHECK(steps(to_global) == list({"x1:p > :vdd"}));
    CHECK(has_caveat(to_global.caveats, "`vdd` in `` is a `.global` net: one net at every"));
    const NetTrace to_ground = trace(db, "x2", "p", TraceDir::Up, 5);
    CHECK(steps(to_ground) == list({"x2:p > :0"}));
    CHECK(has_caveat(to_ground.caveats, "is ground: one net at every level"));
}

void test_trace_stops_where_an_x_line_binds_no_port() {
    const Database db = load_text("no_port", R"(* X lines that bind no port
.subckt cell a b
r1 a b 1
.ends
x1 n cell
x2 n nosuch
y1 n 0
.end
)");
    const NetTrace down = trace(db, "", "n", TraceDir::Down, 5);
    CHECK(steps(down).empty());
    CHECK(has_caveat(down.caveats, "`x1` has 1 nodes, but subckt `cell` has 2 ports"));
    CHECK(has_caveat(down.caveats, "`x2` calls subckt `nosuch`"));
    CHECK(down.connectivity_incomplete);
    CHECK(down.incomplete_due_to == list({"y1"}));
}

void test_trace_of_a_call_cycle_is_cut() {
    const Database db = load_text("cycle", R"(* a subckt that calls itself
.subckt loop a
x1 a loop
.ends
x0 n loop
.end
)");
    // the root and `loop`: no path without a cycle is longer than 6 steps
    const NetTrace down = trace(db, "", "n", TraceDir::Down, 1000);
    CHECK(down.hops.total == 6U);
    CHECK(down.truncated);
    CHECK(has_caveat(down.caveats, "the trace stopped at depth 6: only a call cycle"));
    CHECK(down.hops.items[5].to_scope == "x0.x1.x1.x1.x1.x1");
    CHECK(!trace(db, "", "n", TraceDir::Down, 6).truncated);
}

void test_trace_follows_the_nodes_that_connect_joins() {
    const Database db = load_text("joined", R"(* a port joined to an inner node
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
    const NetTrace down = trace(db, "", "n", TraceDir::Down, 5);
    CHECK(steps(down) == list({":n > x0:a", "x0:a > x0.x1:p"}));
    CHECK(has_caveat(down.caveats, "`a` in `x0` joins the nodes a, inner by `.connect`"));
}

void test_steps_in_pages() {
    const Database db = load_text("step_pages", kBufferDeck);
    NetTrace answer;
    QueryError error;
    Page page;
    page.limit = 1;
    page.has_cursor = true;
    page.cursor = "1";
    CHECK(trace_net(db, "", "in", TraceDir::Down, 5, page, answer, error));
    CHECK(steps(answer) == list({"xb:a > xb.x1:in"}));
    CHECK(answer.hops.total == 2U);
    CHECK(!answer.hops.has_next);
    // the start net can be a full node name
    CHECK(trace_net(db, "", "xb.mid", TraceDir::Down, 5, Page{}, answer, error));
    CHECK(answer.scope == "xb");
    CHECK(steps(answer) == list({"xb:mid > xb.x1:out", "xb:mid > xb.x2:in"}));
    CHECK(!trace_net(db, "", "mud", TraceDir::Down, 5, Page{}, answer, error));
    CHECK(error.kind == QueryError::Kind::NotFound);
}

} // namespace

int main() {
    test_pins_of_a_net_have_their_roles();
    test_physical_view_names_the_node_of_each_pin();
    test_ground_and_global_names_are_one_net_at_every_level();
    test_name_that_a_scope_does_not_have();
    test_full_node_name_is_read_below_the_scope();
    test_pins_in_pages();
    test_x_line_with_no_port_names();
    test_nodes_that_connect_joins_are_one_net();
    test_trace_goes_down_through_ports();
    test_trace_goes_up_along_the_path_of_its_scope();
    test_trace_stops_at_a_net_of_every_level();
    test_trace_stops_where_an_x_line_binds_no_port();
    test_trace_of_a_call_cycle_is_cut();
    test_trace_follows_the_nodes_that_connect_joins();
    test_steps_in_pages();
    return test_result("nets tests");
}
