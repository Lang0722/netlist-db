// Which way a signal goes, found from the transistors alone: the ports of latches, memory cells and
// multiplexers, the nets that are supplies, and that the ways back and forward are the same ones.
#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "query/signals.h"
#include "signal_kit.h"

using namespace signal_kit;
using std::string;

namespace {

Texts inputs(const Net& net, const string& scope, const string& name) {
    Texts texts;
    SignalTraceOptions one;
    one.has_depth = true;
    one.depth = 1;
    for (const SignalRow& row : net.trace_signal(scope, name, one, all_page()).get().steps.items) {
        for (const auto& [pin, from] : row.from) texts.push_back(from);
    }
    std::sort(texts.begin(), texts.end());
    return texts;
}

// Latches and registers that hold their state in different ways
const char* const kLatches = ".subckt weak d e en q\n" // the keeper is always on
                             "xt d m e en tg\nx1 m mb inv\nxk mb m inv\nx2 mb q inv\n.ends\n"
                             ".subckt nweak d e q\n" // one transistor at the input
                             "mi m e d 0 nch\nx1 m mb inv\nxk mb m inv\nx2 mb q inv\n.ends\n"
                             ".subckt short d ck q\n" // the output is a net of the second latch
                             "x0 ck cn inv\nxt1 d m cn ck tg\nx1 m mb inv\nxk1 mb m ck cn tinv\n"
                             "xt2 mb s ck cn tg\nx2 s q inv\nxk2 q s cn ck tinv\n.ends\n"
                             ".subckt weakff d ck q\n"
                             "x0 ck cn inv\nxt1 d m cn ck tg\nx1 m mb inv\nxk1 mb m inv\n"
                             "xt2 mb s ck cn tg\nx2 s sb inv\nxk2 sb s inv\nx3 sb q inv\n.ends\n"
                             ".subckt dynamic d ck cn q\n" // no keeper
                             "xt1 d m cn ck tg\nx1 m mb inv\nxt2 mb s ck cn tg\nx2 s q inv\n.ends\n"
                             // gates that make the inverse of their clock in the cell
                             ".subckt tg1 a y c\nxi c cn inv\nxt a y c cn tg\n.ends\n"
                             ".subckt tinv1 a y e\nxi e en inv\nxt a y e en tinv\n.ends\n"
                             ".subckt oneclock d ck q\n"
                             "x0 ck cn inv\nxt1 d m cn tg1\nx1 m mb inv\nxk1 mb m ck tinv1\n"
                             "xt2 mb s ck tg1\nx2 s q inv\nxk2 q s cn tinv1\n.ends\n";

} // namespace

// ------------------------------------------------------------------- latches

TEST(SignalDirections, ALatchReadsItsInput) {
    TempFolder folder;
    const Net net = load_lines(folder, "latches",
                               string(kLatches) + "xa d e en q1 weak\nxb d e q2 nweak\n"
                                                  "xc d ck q3 short\nxd d ck q4 weakff\n"
                                                  "xe d ck cn q5 dynamic\nxf d ck q6 oneclock\n"
                                                  "xg d e q7 lat\nxh d ck q8 ff\n"
                                                  "xi din d inv\nxj ck cn inv\nxk e en inv\n");
    std::map<string, string> found = roles(net);
    EXPECT_EQ(found["xa"], "in d=d, e=e, en=en; out q=q1");
    EXPECT_EQ(found["xb"], "in d=d, e=e; out q=q2");
    EXPECT_EQ(found["xc"], "in d=d, ck=ck; out q=q3");
    EXPECT_EQ(found["xd"], "in d=d, ck=ck; out q=q4");
    EXPECT_EQ(found["xe"], "in d=d, ck=ck, cn=cn; out q=q5");
    EXPECT_EQ(found["xf"], "in d=d, ck=ck; out q=q6");
    EXPECT_EQ(found["xg"], "in d=d, e=e; out q=q7");
    EXPECT_EQ(found["xh"], "in d=d, ck=ck; out q=q8");
    // so the net on all these inputs has one driver
    EXPECT_EQ(inputs(net, "", "d"), (Texts{"din"}));
    EXPECT_EQ(inputs(net, "", "q4"), (Texts{"ck", "d"}));
}

// Where a second way leads out of a state that is always held, any of the two can write it.
TEST(SignalDirections, WhereNothingTellsTheWay) {
    TempFolder folder;
    const Net net = load_lines(
        folder, "open",
        ".subckt two d0 d1 s sn q\n"
        "x0 d0 m s sn tg\nx1 d1 m sn s tg\nx2 m mb inv\nxk mb m inv\nx3 mb q inv\n.ends\n"
        ".subckt bus d e en oe oen q io\n"
        "xt d m e en tg\nx1 m mb inv\nxk mb m inv\nx2 mb q inv\nxo mb io oe oen tg\n.ends\n"
        "xa d0 d1 s sn q1 two\nxb d2 e en oe oen q2 io bus\n"
        "xc a b s sn tg\n");
    std::map<string, string> found = roles(net);
    EXPECT_EQ(found["xa"], "in s=s, sn=sn; out q=q1; inout d0=d0, d1=d1");
    EXPECT_EQ(found["xb"], "in e=e, en=en, oe=oe, oen=oen; out q=q2; inout d=d2, io=io");
    EXPECT_EQ(found["xc"], "in c=s, cn=sn; inout a=a, y=b");
}

// The first latch writes the second one, also where the two are no cells.
TEST(SignalDirections, TheSecondLatchDoesNotWriteTheFirst) {
    TempFolder folder;
    for (const string& keepers : {string("xk1 mb m ck cn tinv\nxk2 sb s cn ck tinv\n"),
                                  string("xk1 mb m inv\nxk2 sb s inv\n")}) {
        const Net net = load_lines(folder, "two" + std::to_string(keepers.size()),
                                   "xt1 d m cn ck tg\nx1 m mb inv\nxt2 mb s ck cn tg\n"
                                   "x2 s sb inv\nx3 sb q inv\n" +
                                       keepers + "vd d 0 1\nvck ck 0 0\nvcn cn 0 1\n");
        EXPECT_EQ(inputs(net, "", "m"), (Texts{"ck", "cn", "d"})) << keepers;
        EXPECT_EQ(inputs(net, "", "s"), (Texts{"ck", "cn", "mb"})) << keepers;
    }
}

// In a divider by two the two latches write each other, one while the clock is low and the other
// while it is high. Also where nothing tells that the two clocks are never on together
TEST(SignalDirections, ADividerByTwo) {
    TempFolder folder;
    for (const string& clock : {string("xi ck cn inv\n"), string("vcn cn 0 1\n")}) {
        const Net net = load_lines(folder, "half" + std::to_string(clock.size()),
                                   "xt1 s m cn ck tg\nx1 m mb inv\nxk1 mb m ck cn tinv\n"
                                   "xt2 mb s ck cn tg\nx2 s q inv\nxk2 q s cn ck tinv\n"
                                   "xo q out inv\nvck ck 0 0\n" +
                                       clock);
        EXPECT_EQ(inputs(net, "", "m"), (Texts{"ck", "cn", "s"})) << clock;
        EXPECT_EQ(inputs(net, "", "s"), (Texts{"ck", "cn", "mb"})) << clock;
    }
}

// Flat registers in a row, as after the layout. Whether a latch writes the next one depends on what
// writes it, back to the first one. In a ring there is no first one.
TEST(SignalDirections, ARowAndARingOfRegisters) {
    TempFolder folder;
    const auto registers = [](size_t count, const string& first) {
        string lines = "vck ck 0 0\nxi ck cn inv\n", d = first;
        for (size_t k = 0; k < count; ++k) {
            const string n = std::to_string(k);
            lines += "xa" + n + " " + d + " m" + n + " cn ck tg\nxb" + n + " m" + n + " mb" + n +
                     " inv\nxc" + n + " mb" + n + " m" + n + " ck cn tinv\n";
            d = "q" + n;
            lines += "xd" + n + " mb" + n + " s" + n + " ck cn tg\nxe" + n + " s" + n + " " + d +
                     " inv\nxf" + n + " " + d + " s" + n + " cn ck tinv\n";
        }
        return lines;
    };
    const Net row = load_lines(folder, "row", registers(1000, "d") + "vd d 0 1\n");
    EXPECT_EQ(inputs(row, "", "m0"), (Texts{"ck", "cn", "d"}));
    EXPECT_EQ(inputs(row, "", "m999"), (Texts{"ck", "cn", "q998"}));
    EXPECT_EQ(inputs(row, "", "q999"), (Texts{"ck", "cn", "mb999"}));
    const SignalTraceInfo clock = ahead(row, "", "ck");
    EXPECT_EQ(clock.all_steps, 4001u); // `cn`, and 2,000 latches by each of the two clocks
    EXPECT_FALSE(clock.truncated);

    const Net ring = load_lines(folder, "ring", registers(10, "q9"));
    for (const string n : {"0", "1", "9"}) {
        const string before = n == "0" ? "9" : std::to_string(std::stoi(n) - 1);
        EXPECT_EQ(inputs(ring, "", "m" + n), (Texts{"ck", "cn", "q" + before}));
        EXPECT_EQ(inputs(ring, "", "s" + n), (Texts{"ck", "cn", "mb" + n}));
    }
}

// ------------------------------------------------------------ memory cells, pass transistors

TEST(SignalDirections, ABitAndItsBitLines) {
    TempFolder folder;
    const Net net = load_lines(
        folder, "bits",
        // a bit with a port of its own to read it
        ".subckt core bl blb wl t c\n"
        "mn1 t c 0 0 nch\nmp1 t c vdd vdd pch\nmn2 c t 0 0 nch\nmp2 c t vdd vdd pch\n"
        "ma1 bl wl t 0 nch\nma2 blb wl c 0 nch\n.ends\n"
        ".subckt bit8 wbl wblb wwl rbl rwl\n"
        "xc wbl wblb wwl t c core\nmr1 rbl rwl r 0 nch\nmr2 r c 0 0 nch\n.ends\n"
        "xa bl blb wl bit\nxb bl blb wl2 bit\nxc w wb wwl rbl rwl bit8\n"
        // the bit lines: a precharge, and a driver behind a column switch
        "mp bl pc vdd vdd pch\nmq blb pc vdd vdd pch\nxw din bl we wen tg\nvd din 0 1\n");
    std::map<string, string> found = roles(net);
    EXPECT_EQ(found["xa"], "in wl=wl; inout bl=bl, blb=blb");
    EXPECT_EQ(found["xc"], "in wwl=wwl, rwl=rwl; out rbl=rbl; inout wbl=w, wblb=wb");
    EXPECT_EQ(inputs(net, "", "bl"),
              (Texts{"blb", "blb", "din", "pc", "we", "wen", "wl", "wl2"}));
}

// A multiplexer of N transistors with a transistor that only keeps its high level
TEST(SignalDirections, AKeeperIsNoDriver) {
    TempFolder folder;
    const Net net = load_lines(folder, "mux",
                               "m0 x s d0 0 nch\nm1 x sn d1 0 nch\nmk x y vdd vdd pch\n"
                               "xi x y inv\nxs s sn inv\n"
                               "xa a d0 s2 s2n tg\nxb b d1 s2 s2n tg\n");
    // `d0` comes from `a`, and not from the keeper behind the multiplexer
    EXPECT_EQ(inputs(net, "", "d0"), (Texts{"a", "s2", "s2n"}));
    EXPECT_EQ(inputs(net, "", "x"), (Texts{"d0", "d1", "s", "sn", "y"}));
}

// A decoder turns one switch on at a time, so the inputs do not drive each other; and an input
// without a driver is one to the trace: its net can have a wrong name.
TEST(SignalDirections, MultiplexersWithTheirDecoders) {
    TempFolder folder;
    const Net net = load_lines(
        folder, "tree",
        ".subckt dec a b s0 s1 s2 s3\n"
        "xa a an inv\nxb b bn inv\n"
        "x0 an bn n0 nd2\nx1 a bn n1 nd2\nx2 an b n2 nd2\nx3 a b n3 nd2\n"
        "xy0 n0 s0 inv\nxy1 n1 s1 inv\nxy2 n2 s2 inv\nxy3 n3 s3 inv\n.ends\n"
        ".subckt mux4 i0 i1 i2 i3 a b z\n"
        "xd a b s0 s1 s2 s3 dec\n"
        "xj0 s0 sn0 inv\nxj1 s1 sn1 inv\nxj2 s2 sn2 inv\nxj3 s3 sn3 inv\n"
        "xt0 i0 z s0 sn0 tg\nxt1 i1 z s1 sn1 tg\nxt2 i2 z s2 sn2 tg\nxt3 i3 z s3 sn3 tg\n.ends\n"
        "xm0 a0 a1 a2 a3 a b m0 mux4\nxm1 b0 b1 b2 b3 a b m1 mux4\n"
        "xn m0 m1 c0 c1 c d z mux4\nxz z q inv\n"
        "xi0 w a0 inv\nxi1 w a1 inv\nxi2 w a2 inv\nxi3 w a3 inv\n"
        // the same with the switches at this level, and N transistors alone
        "xd e f s0 s1 s2 s3 dec\n"
        "m0 x s0 a0 0 nch\nm1 x s1 a1 0 nch\nm2 x s2 k 0 nch\nm3 x s3 a3 0 nch\n"
        "mk k g a2 0 nch\nxx x qx inv\n");
    const SignalTraceInfo trace = back(net, "", "q");
    EXPECT_EQ(steps(trace), (Texts{"1 q < xz inv.y(a=z) inverts",
                                   "2 z < xn mux4.z(i0=m0, a=c, b=d)",
                                   "2 z < xn mux4.z(i1=m1, a=c, b=d)",
                                   "2 z < xn mux4.z(i2=c0, a=c, b=d)",
                                   "2 z < xn mux4.z(i3=c1, a=c, b=d)",
                                   "3 m0 < xm0 mux4.z(i{i}=a{i}, a=a, b=b) for i=0..3",
                                   "3 m1 < xm1 mux4.z(i{i}=b{i}, a=a, b=b) for i=0..3",
                                   "4 a{i} < xi{i} inv.y(a=w) inverts for i=0..3"}));
    EXPECT_EQ(ends(trace), (Texts{"undriven 11: c, d, c0, c1, a, b, b{0..3}, w"}));
    // `k` comes from `a2`, and not through two switches from the other inputs
    EXPECT_EQ(inputs(net, "", "k"), (Texts{"a2", "g"}));
}

// ------------------------------------------------------------------ supplies

TEST(SignalDirections, SuppliesWithoutTheirNames) {
    TempFolder folder;
    const Net net = load_text(folder, "numbers",
                              "* numbers\n.model nch nmos level=1\n.model pch pmos level=1\n"
                              ".subckt inv 1 2 3 4\n"
                              "m1 2 1 3 3 nch\nm2 2 1 4 4 pch\n.ends\n"
                              ".subckt nd2 1 2 3 4 5\n"
                              "m1 3 1 6 4 nch\nm2 6 2 4 4 nch\n"
                              "m3 3 1 5 5 pch\nm4 3 2 5 5 pch\n.ends\n"
                              "x1 1 2 0 9 inv\nx2 2 3 4 0 9 nd2\nv1 9 0 1\n");
    std::map<string, string> found = roles(net);
    EXPECT_EQ(found["x1"], "in 1=1; out 2=2; supply 3=0, 4=9");
    EXPECT_EQ(found["x2"], "in 1=2, 2=3; out 3=4; supply 4=0, 5=9");
}

// ------------------------------------------------------------ back and forward

namespace {

namespace sig = spice::signal;

// Of each net of the steps: what it follows, as `decide` says, and the same from `followers`
void expect_symmetric(Signals& signals) {
    sig::Drivers drivers(signals.blocks(), signals.circuit().root_cell);
    sig::Flat& flat = drivers.flat();
    const size_t shared = signals.circuit().shared_nodes.size();
    std::vector<sig::Place> places = {0};
    std::set<sig::Net> nets;
    for (size_t k = 0; k < places.size(); ++k) {
        const spice::Cell& cell = flat.cell(places[k]);
        for (size_t node = 0; node < shared + cell.ports + cell.nodes.size(); ++node) {
            nets.insert(flat.net(places[k], static_cast<spice::NodeId>(node)));
        }
        const std::uint32_t devices = flat.table(places[k]).devices;
        for (std::uint32_t call = 0; call < cell.calls.size(); ++call) {
            const bool is_cell = flat.table(places[k]).kinds[devices + call].does ==
                                 sig::Does::Cell;
            if (is_cell && drivers.ties().model_at(places[k], call) == nullptr) {
                places.push_back(flat.child(places[k], call));
            }
        }
    }
    std::set<std::pair<sig::Net, sig::Net>> back, forward;
    std::vector<sig::Net> found;
    for (const sig::Net net : nets) {
        if (flat.supply(net) != 0) continue;
        if (!drivers.stages().is_inner(net)) {
            for (const sig::Driver& driver : drivers.decide(net).drivers) {
                for (const sig::Input& input : driver.inputs) back.emplace(input.net, net);
            }
        }
        drivers.followers(net, found);
        for (const sig::Net follower : found) {
            if (flat.supply(follower) == 0) forward.emplace(net, follower);
        }
    }
    EXPECT_GT(back.size(), 10u);
    EXPECT_EQ(back, forward);
}

} // namespace

TEST(SignalDirections, BackAndForwardAgreeOnEachNet) {
    TempFolder folder;
    const Net chip = load_chip();
    chip.session().with_signals(expect_symmetric);
    const Net latches = load_lines(folder, "all",
                                   string(kLatches) + "xa d e en q1 weak\nxb d e q2 nweak\n"
                                                      "xc q1 ck q3 short\nxd q2 ck q4 weakff\n"
                                                      "xe q3 ck cn q5 dynamic\n"
                                                      "xf q5 ck q6 oneclock\n");
    latches.session().with_signals(expect_symmetric);
}
