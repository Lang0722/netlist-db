// `trace_signal`: the way of a signal through gates, registers, a RAM, an amplifier and other
// devices, back, forward and between two nets.
#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "signal_kit.h"

using namespace signal_kit;
using std::string;

namespace {

SignalTraceOptions through(SignalTraceOptions options = {}) {
    options.through_registers = true;
    return options;
}
SignalTraceOptions deep(std::uint32_t depth) {
    SignalTraceOptions options;
    options.has_depth = true;
    options.depth = depth;
    return options;
}

} // namespace

// --------------------------------------------------------------- a small chip

TEST(QueryTraceSignal, BackToWhatDecidesANet) {
    const Net chip = load_chip();
    const SignalTraceInfo trace = back(chip, "", "out[2]");
    EXPECT_EQ(trace.net, "out[2]");
    EXPECT_EQ(trace.direction, "back");
    // an inverter, the bit line with its precharge and its cells, and the registers that drive the
    // word lines
    EXPECT_EQ(steps(trace),
              (Texts{"1 out[2] < xram.xs2 inv.y(a=xram.blb[2]) inverts",
                     "2 xram.blb[2] < xram transistors(mq2.g=pc) inverts",
                     "2 xram.blb[2] < xram.xc{i}_2 bit.blb(bl=xram.bl[2], wl=wl[{i}]) register "
                     "for i=0..3",
                     "3 wl[{i}] < xl1.xf{i} ff.q(d=xl1.n[{i}], ck=xl1.cki) register for i=0..3"}));
    EXPECT_EQ(trace.all_steps, 10u);
    EXPECT_EQ(ends(trace),
              (Texts{"register 8: xram.xc{0..3}_2.blb, xl1.xf{0..3}.q", "source 1: vpc"}));
    EXPECT_EQ(trace.supplies, (Texts{"vdd"}));
    EXPECT_FALSE(trace.truncated);
    EXPECT_EQ(trace.caveats, Texts{});
}

TEST(QueryTraceSignal, ForwardToWhatFollowsANet) {
    const Net chip = load_chip();
    const SignalTraceInfo trace = ahead(chip, "", "ck");
    EXPECT_EQ(steps(trace), (Texts{"1 xl0.ckb < xl0.xb1 inv.y(a=ck) inverts",
                                   "1 xl1.ckb < xl1.xb1 inv.y(a=ck) inverts",
                                   "2 xl0.cki < xl0.xb2 inv.y(a=xl0.ckb) inverts",
                                   "2 xl1.cki < xl1.xb2 inv.y(a=xl1.ckb) inverts",
                                   "3 w[{i}] < xl0.xf{i} ff.q(ck=xl0.cki) register for i=0..3",
                                   "3 wl[{i}] < xl1.xf{i} ff.q(ck=xl1.cki) register for i=0..3"}));
    EXPECT_EQ(ends(trace), (Texts{"register 8: xl{0..1}.xf{0..3}.ck"}));
}

TEST(QueryTraceSignal, TheShortestWayBetweenTwoNets) {
    const Net chip = load_chip();
    const SignalTraceInfo way = chip.trace_signal("", "ck", way_to("out[1]")).get();
    EXPECT_TRUE(way.is_found);
    EXPECT_EQ(way.direction, "path");
    EXPECT_EQ(steps(way), (Texts{"1 xl1.ckb < xl1.xb1 inv.y(a=ck) inverts",
                                 "2 xl1.cki < xl1.xb2 inv.y(a=xl1.ckb) inverts",
                                 "3 wl[0] < xl1.xf0 ff.q(ck=xl1.cki) register",
                                 "4 xram.blb[1] < xram.xc0_1 bit.blb(wl=wl[0])",
                                 "5 out[1] < xram.xs1 inv.y(a=xram.blb[1]) inverts"}));
    // asked from its end it is the same way, and the answer says where it starts
    const SignalTraceInfo other = chip.trace_signal("", "out[1]", way_to("ck")).get();
    EXPECT_TRUE(other.is_found);
    EXPECT_EQ(steps(other), steps(way));
    EXPECT_EQ((Texts{other.net, other.to}), (Texts{"ck", "out[1]"}));
    // the reference of the regulator does not go to the RAM
    const SignalTraceInfo none = chip.trace_signal("", "vref", way_to("out[1]")).get();
    EXPECT_FALSE(none.is_found);
    EXPECT_EQ(none.all_steps, 0u);
}

TEST(QueryTraceSignal, BackFromTheOutputOfARegulator) {
    const Net chip = load_chip();
    const SignalTraceInfo trace = back(chip, "", "vreg");
    EXPECT_EQ(steps(trace),
              (Texts{"1 vreg < transistors(xldo.mpass.g=xldo.g) inverts",
                     "2 xldo.g < xldo transistors(m1.g=vref, m3.g=xldo.x, mt.g=vb) inverts",
                     "3 xldo.x < xldo transistors(m2.g=xldo.fb, mt.g=vb) inverts",
                     "4 xldo.fb < xldo resistor(r1.1=vreg)"}));
    EXPECT_EQ(ends(trace), (Texts{"source 2: vref, vb"}));
}

TEST(QueryTraceSignal, ThroughRegistersAndAsDeepAsAsked) {
    const Net chip = load_chip();
    const SignalTraceInfo all = chip.trace_signal("", "out[2]", through(), all_page()).get();
    EXPECT_EQ(ends(all), (Texts{"source 7: vpc, ven, vck, vin{0..3}"}));
    EXPECT_EQ(all.all_steps, 31u);
    const SignalTraceInfo on =
        chip.trace_signal("", "in[1]", through(forward()), all_page()).get();
    EXPECT_EQ(steps(on),
              (Texts{"1 xl0.n[1] < xl0.xn1 nd2.y(a=in[1]) inverts",
                     "2 w[1] < xl0.xf1 ff.q(d=xl0.n[1]) register",
                     "3 xl1.n[1] < xl1.xn1 nd2.y(a=w[1]) inverts",
                     "4 wl[1] < xl1.xf1 ff.q(d=xl1.n[1]) register",
                     "5 xram.bl[{i}] < xram.xc1_{i} bit.bl(wl=wl[1]) for i=0..3",
                     "5 xram.blb[{i}] < xram.xc1_{i} bit.blb(wl=wl[1]) for i=0..3",
                     "6 out[{i}] < xram.xs{i} inv.y(a=xram.blb[{i}]) inverts for i=0..3"}));
    EXPECT_EQ(ends(on), (Texts{"unread 4: out[{0..3}]"}));
    // the nets where it stopped are an end of their own
    const SignalTraceInfo one = chip.trace_signal("", "w[0]", deep(1), all_page()).get();
    EXPECT_EQ(steps(one), (Texts{"1 w[0] < xl0.xf0 ff.q(d=xl0.n[0], ck=xl0.cki) register"}));
    EXPECT_EQ(ends(one), (Texts{"depth 2: xl0.n[0], xl0.cki"}));
}

// In a flip-flop the trace starts at all the nets of its latch, and goes on through the other one.
TEST(QueryTraceSignal, FromInsideOfARegister) {
    const Net chip = load_chip();
    const SignalTraceInfo on = ahead(chip, "xl0.xf0", "m");
    EXPECT_EQ(steps(on),
              (Texts{"1 xl0.xf0.s < xl0.xf0.xt3 tg.y(a=xl0.xf0.mb) register holds w[0], xl0.xf0.sf",
                     "2 xl1.n[0] < xl1.xn0 nd2.y(a=w[0]) inverts",
                     "3 wl[0] < xl1.xf0 ff.q(d=xl1.n[0]) register"}));
    EXPECT_EQ(on.caveats, (Texts{"`xl0.xf0.m` holds one state with `xl0.xf0.mf`, `xl0.xf0.mb`: the "
                                 "trace starts at each of them"}));
    const SignalTraceInfo from = back(chip, "xl0.xf0", "s");
    EXPECT_EQ(steps(from)[0],
              "1 xl0.xf0.s < xl0.xf0.xt3 tg.y(a=xl0.xf0.mb, c=xl0.xf0.cp, cn=xl0.xf0.cn) register "
              "holds w[0], xl0.xf0.sf");
    EXPECT_EQ(ends(from), (Texts{"source 3: vin0, ven, vck"}));
    // a bit of the RAM: its bit lines and its word line write it
    const SignalTraceInfo bit = chip.trace_signal("xram.xc0_0", "t", deep(1), all_page()).get();
    EXPECT_EQ(steps(bit), (Texts{"1 xram.xc0_0.t < xram.xc0_0 transistors(ma1.d=xram.bl[0], "
                                 "ma1.g=wl[0], ma2.d=xram.blb[0]) register holds xram.xc0_0.c"}));
}

TEST(QueryTraceSignal, OneNetByAnyOfItsNames) {
    const Net chip = load_chip();
    for (const auto& [scope, name] : std::vector<std::pair<string, string>>{
             {"", "w[0]"}, {"", "XL1.D[0]"}, {"xl0", "q[0]"}, {"xl1", "d[0]"}}) {
        const SignalTraceInfo trace = back(chip, scope, name);
        EXPECT_EQ(trace.net, "w[0]") << scope << " " << name;
        EXPECT_EQ(trace.all_steps, 4u) << scope << " " << name;
    }
    // asked from inside of the register, its latches are the steps
    const SignalTraceInfo inside = back(chip, "xl0.xf0", "q");
    EXPECT_EQ(inside.net, "w[0]");
    EXPECT_EQ(steps(inside)[0],
              "1 w[0] < xl0.xf0.xs1 inv.y(xl0.xf0.xt3.a=xl0.xf0.mb, xl0.xf0.xt3.c=xl0.xf0.cp, "
              "xl0.xf0.xt3.cn=xl0.xf0.cn) register holds xl0.xf0.s, xl0.xf0.sf");
}

// An instance in one of the same name: `xi0.n` is a net of the one and of the other
TEST(QueryTraceSignal, FullNames) {
    TempFolder folder;
    const Net net = load_lines(folder, "same",
                               ".subckt buf a y\nxi0 a n inv\nxi1 n y inv\n.ends\n"
                               ".subckt blk a y\nxi0 a n buf\nxi1 n y buf\n.ends\n"
                               "xi0 in out blk\nv1 in 0 1\n");
    SignalTraceOptions options;
    const auto trace = [&](const string& name) {
        return net.trace_signal("xi0", name, options, all_page()).get();
    };
    EXPECT_EQ(trace("xi0.n").net, "xi0.xi0.n");
    options.are_full_names = true;
    EXPECT_EQ(trace("xi0.n").net, "xi0.n");
    options.to = "xi0.n";
    EXPECT_EQ(steps(trace("in")), (Texts{"1 xi0.n < xi0.xi0 buf.y(a=in)"}));
}

TEST(QueryTraceSignal, WhatCannotBeTraced) {
    const Net chip = load_chip();
    const auto message = [&](const string& scope, const string& name,
                             const SignalTraceOptions& options) {
        return chip.trace_signal(scope, name, options, all_page()).err().message;
    };
    EXPECT_EQ(message("", "nope", {}), "no net in `(top level)` named `nope`");
    EXPECT_EQ(message("xl9", "n", {}), "no element named `xl9`; did you mean xl0, xl1?");
    EXPECT_EQ(message("", "vdd", forward()),
              "`vdd` is a supply: it goes to every gate that it feeds (`net_summary` says what is "
              "on it)");
    EXPECT_EQ(message("xl0", "0", {}),
              "`0` is the ground: it goes to every gate that it feeds (`net_summary` says what is "
              "on it)");
    EXPECT_EQ(message("", "ck", way_to("xl0.ck")), "the two names are of one net");
}

// What the answer is about, where that is not all of the deck
TEST(QueryTraceSignal, WhatIsNotInTheAnswer) {
    TempFolder folder;
    const Net alter = load_lines(folder, "alter", "x1 a b inv\nva a 0 1\n.alter\nva a 0 0\n");
    EXPECT_EQ(back(alter, "", "b").caveats,
              (Texts{"the answer is for the first run: the deck has 1 `.alter` block"}));
    // (an X line with too many nodes is none of the subckt, and it can drive each net)
    const Net wrong = load_lines(folder, "wrong", "x1 a b inv\nva a 0 1\nx2 a b c d inv\n");
    EXPECT_EQ(ends(back(wrong, "", "b")), (Texts{"source 1: va", "unknown 2: x2.n1, x2.n2"}));
    EXPECT_EQ(back(wrong, "", "b").caveats,
              (Texts{"a line that calls `inv` makes no instance (query `diagnostics`), so nothing "
                     "tells what it does to its pins",
                     "the circuit is without 1 line that has an error (query `diagnostics`): a "
                     "signal can go on there"}));
    const Net cells = load_text(folder, "cells", string("* cells alone\n") + kCells);
    EXPECT_EQ(ends(back(cells, "", "vdd")), (Texts{"source 1: vdd"}));
}

TEST(QueryTraceSignal, PagesOfTheRows) {
    const Net chip = load_chip();
    const Texts all = steps(chip.trace_signal("", "out[2]", through(), all_page()).get());
    Texts seen;
    Page page = page_of_size(4);
    for (size_t calls = 0; calls < all.size(); ++calls) {
        const SignalTraceInfo some = chip.trace_signal("", "out[2]", through(), page).get();
        EXPECT_EQ(some.steps.total, all.size());
        EXPECT_EQ(some.all_steps, 31u);
        for (const string& text : steps(some)) seen.push_back(text);
        if (!some.steps.has_next) break;
        page = page_after(4, some.steps.next_cursor);
    }
    EXPECT_EQ(seen, all);
}

// ----------------------------------------------------- gates and other devices

const char* const kGates = "x1 a b inv\n"
                           "xn b c d nd2\n"
                           "xo d e f nr2\n"
                           "xt f g s sn tg\n"
                           "xs s sn inv\n"
                           "xi g h s sn tinv\n"
                           "va a 0 1\nvc c 0 1\nve e 0 0\nvs s 0 1\n";

TEST(QueryTraceSignal, GatesAndWhatTheyInvert) {
    TempFolder folder;
    const Net net = load_lines(folder, "gates", kGates);
    const SignalTraceInfo trace = back(net, "", "h");
    EXPECT_EQ(steps(trace), (Texts{"1 h < xi tinv.y(a=g, e=s, en=sn) inverts",
                                   "2 g < xt tg.y(a=f, c=s, cn=sn)",
                                   "2 sn < xs inv.y(a=s) inverts",
                                   "3 f < xo nr2.y(a=d, b=e) inverts",
                                   "4 d < xn nd2.y(a=b, b=c) inverts",
                                   "5 b < x1 inv.y(a=a) inverts"}));
    EXPECT_EQ(ends(trace), (Texts{"source 4: vs, ve, vc, va"}));
    const SignalTraceInfo on = ahead(net, "", "s");
    EXPECT_EQ(steps(on), (Texts{"1 g < xt tg.y(c=s)", "1 h < xi tinv.y(e=s) inverts",
                                "1 sn < xs inv.y(a=s) inverts"}));
    EXPECT_EQ(ends(on), (Texts{"unread 1: h"}));
    const SignalTraceInfo way = net.trace_signal("", "a", way_to("h"), all_page()).get();
    EXPECT_EQ(way.all_steps, 5u);
    EXPECT_TRUE(way.has_sense);
    EXPECT_FALSE(way.inverts); // four times
}

// The same gates with no cells: the rows name the transistors, and the way is the same.
TEST(QueryTraceSignal, AFlatNetlist) {
    TempFolder folder;
    const Net net = load_lines(folder, "flat",
                               "mn9 b a 0 0 nch\nmp9 b a vdd vdd pch\n"
                               "mn1 d b n1 0 nch\nmn2 n1 c 0 0 nch\n"
                               "mp1 d b vdd vdd pch\nmp2 d c vdd vdd pch\n"
                               "mn3 f d 0 0 nch\nmn4 f e 0 0 nch\n"
                               "mp3 f d p1 vdd pch\nmp4 p1 e vdd vdd pch\n"
                               "mn5 f s g 0 nch\nmp5 f sn g vdd pch\n"
                               "mn6 sn s 0 0 nch\nmp6 sn s vdd vdd pch\n"
                               "mn7 h s n2 0 nch\nmn8 n2 g 0 0 nch\n"
                               "mp7 h sn p2 vdd pch\nmp8 p2 g vdd vdd pch\n"
                               "va a 0 1\nvc c 0 1\nve e 0 0\nvs s 0 1\n");
    const SignalTraceInfo trace = back(net, "", "h");
    EXPECT_EQ(steps(trace), (Texts{"1 h < transistors(mn7.g=s, mp7.g=sn, mn8.g=g) inverts",
                                   "2 sn < transistors(mn6.g=s) inverts",
                                   "2 g < pass transistor(mn5.d=f, mn5.g=s, mp5.g=sn)",
                                   "3 f < transistors(mn3.g=d, mn4.g=e) inverts",
                                   "4 d < transistors(mn1.g=b, mn2.g=c) inverts",
                                   "5 b < transistors(mn9.g=a) inverts"}));
    EXPECT_EQ(ends(trace), (Texts{"source 4: vs, ve, vc, va"}));
    EXPECT_EQ(trace.supplies, (Texts{"vdd"}));
}

// A resistor beside a source follower: the signal is on both of its sides, so that the way through
// it is the shorter one.
TEST(QueryTraceSignal, AResistorIsNoStep) {
    TempFolder folder;
    const Net net = load_lines(folder, "follower",
                               "x1 in a inv\nm1 vdd a n 0 nch\nr1 a n 10k\nx2 n out inv\n"
                               "vin in 0 1\n");
    EXPECT_EQ(steps(back(net, "", "out")), (Texts{"1 out < x2 inv.y(a=n) inverts",
                                                  "2 n < transistors(m1.g=a)",
                                                  "2 n < resistor(r1.1=a)",
                                                  "2 a < x1 inv.y(a=in) inverts"}));
    EXPECT_EQ(steps(ahead(net, "", "in")), (Texts{"1 a < x1 inv.y(a=in) inverts",
                                                  "2 n < transistors(m1.g=a)",
                                                  "2 n < resistor(r1.1=a)",
                                                  "2 out < x2 inv.y(a=n) inverts"}));
    const SignalTraceInfo way = net.trace_signal("", "in", way_to("out")).get();
    EXPECT_EQ(steps(way), (Texts{"1 a < x1 inv.y(a=in) inverts", "1 n < resistor(r1.1=a)",
                                 "2 out < x2 inv.y(a=n) inverts"}));
}

TEST(QueryTraceSignal, SourcesCapacitorsAndAPowerSwitch) {
    TempFolder folder;
    const Net net = load_lines(folder, "others",
                               "mn z in 0 0 nch\nmp z in vddsw vddsw pch\n"
                               "mh vddsw slp vdd vdd pch w=10u l=0.1u\n"
                               "xd sl2 sb inv\nxe sb sd inv\n"
                               "mi vddio sb vdd vdd pch w=10u l=0.1u\n"
                               "mj vddio sd vdd vdd pch w=10u l=0.1u\n"
                               "e1 ea 0 z 0 2\n"
                               "g1 0 ga z 0 1m\nrg ga 0 1k\n"
                               "e2 ey 0 vol='v(z)*v(in)'\n"
                               "cc z cz 1f\n"
                               "vin in 0 1\nvslp slp 0 0\n");
    EXPECT_EQ(steps(back(net, "", "z")), (Texts{"1 z < transistors(mn.g=in) inverts"}));
    EXPECT_EQ(back(net, "", "z").supplies, (Texts{"vddsw"}));
    EXPECT_EQ(steps(ahead(net, "", "z")), (Texts{"1 cz < capacitor(cc.1=z)",
                                                 "1 ea < controlled source(e1.n3=z)",
                                                 "1 ey < controlled source(e2.value=z)",
                                                 "1 ga < controlled source(g1.n3=z)"}));
    // only a capacitor is on it
    EXPECT_EQ(steps(back(net, "", "cz"))[0], "1 cz < capacitor(cc.1=z)");
    // what makes a supply, and not the gates that it feeds
    const SignalTraceInfo supply = back(net, "", "vddsw");
    EXPECT_EQ(steps(supply), (Texts{"1 vddsw < pass transistor(mh.s=vdd, mh.g=slp)"}));
    EXPECT_EQ(ends(supply), (Texts{"source 2: vdd, vslp"}));
    EXPECT_EQ(ends(ahead(net, "", "slp")), (Texts{"supply 1: vddsw"}));
    // one end, although two transistors make it
    EXPECT_EQ(ends(ahead(net, "", "sl2")), (Texts{"supply 1: vddio"}));
}

// ------------------------------------------------------------------- the ends

TEST(QueryTraceSignal, WhereItEnds) {
    TempFolder folder;
    const Net net = load_lines(folder, "ends",
                               "xi floating y inv\n"
                               "r1 vdd mid 10k\nr2 mid 0 10k\nxm mid ym inv\n"
                               "xo a out inv\nrload out 0 1meg\nva a 0 1\n"
                               "xq uo sense nosuch\nxu uo yu inv\n"
                               "x1 lonely mosfetless\n"
                               "mk1 t c 0 0 nch\nmk2 t c vdd vdd pch\n"
                               "mk3 c t 0 0 nch\nmk4 c t vdd vdd pch\n");
    EXPECT_EQ(ends(back(net, "", "y")), (Texts{"undriven 1: floating"}));
    EXPECT_EQ(ends(back(net, "", "ym")), (Texts{"constant 1: mid"}));
    EXPECT_EQ(ends(back(net, "", "out")), (Texts{"source 1: va"})); // (the load says nothing)
    const SignalTraceInfo unknown = back(net, "", "yu");
    EXPECT_EQ(ends(unknown), (Texts{"unknown 1: xq.n1"}));
    EXPECT_EQ(unknown.caveats,
              (Texts{"the deck has no subckt `nosuch`, so nothing tells what it does to its "
                     "pins"}));
    EXPECT_EQ(ends(back(net, "", "lonely")), (Texts{"unknown 1: x1.n1"}));
    // two inverters in a ring that nothing writes
    EXPECT_EQ(ends(back(net, "", "t")), (Texts{"register 1: t"}));
    EXPECT_EQ(ends(ahead(net, "", "t")), (Texts{"unread 1: t"}));
    EXPECT_EQ(ends(ahead(net, "", "a")), (Texts{"unread 1: out"}));
}

// With a subckt as the top its ports lead outside: into an input the signal comes, and from an
// output it goes.
TEST(QueryTraceSignal, PortsOfTheTop) {
    const Net lane = load_top(repo("tests/decks/signals.sp"), "lane");
    EXPECT_EQ(ends(back(lane, "", "q[1]")), (Texts{"port 3: d[1], en, ck"}));
    EXPECT_EQ(ends(ahead(lane, "", "ck")), (Texts{"register 4: xf{0..3}.ck"}));
    EXPECT_EQ(ends(ahead(lane, "", "q[1]")), (Texts{"port 1: q[1]"}));
    EXPECT_EQ(ends(back(lane, "", "d[1]")), (Texts{"port 1: d[1]"}));
}

// --------------------------------------------------- extractions and PDK names

TEST(QueryTraceSignal, TheWiresOfAnExtraction) {
    TempFolder folder;
    const Net net = load_lines(folder, "wires",
                               ".subckt two a y\n"
                               "ra1 a a#1 12\nra2 a a#2 15\n"
                               "mn1 n#1 a#1 0 0 nch w=1u l=0.1u\n"
                               "mp1 n#2 a#2 vdd vdd pch w=2u l=0.1u\n"
                               "rn1 n#1 n 3\nrn2 n#2 n 4\nrn3 n n#3 20\nrn4 n n#4 21\n"
                               "mn2 y#1 n#3 0 0 nch w=1u l=0.1u\n"
                               "mp2 y#2 n#4 vdd vdd pch w=2u l=0.1u\n"
                               "ry1 y#1 y 3\nry2 y#2 y 4\n"
                               "cn n 0 1f\ncc n y 0.2f\n"
                               ".ends\n"
                               "x1 in out two\nvin in 0 1\n");
    const string wires = "8 resistors below 1 kOhm and 2 capacitors in `two` are read as wires of "
                         "an extraction: the nodes that the resistors join are one net, and no "
                         "signal goes through the capacitors";
    const SignalTraceInfo trace = back(net, "", "out");
    EXPECT_EQ(steps(trace), (Texts{"1 out < x1 two.y(a=in)"}));
    EXPECT_EQ(trace.caveats, (Texts{wires}));
    // by the name of one of its pieces
    const SignalTraceInfo piece = back(net, "x1", "n#3");
    EXPECT_EQ(piece.net, "x1.n");
    EXPECT_EQ(steps(piece), (Texts{"1 x1.n < x1 transistors(mn1.g=in) inverts"}));
    EXPECT_EQ(piece.caveats,
              (Texts{"`n#3` is one net with `x1.n`: a wire joins them (a source of 0 V, or a "
                     "resistor of an extraction)",
                     wires}));
}

TEST(QueryTraceSignal, ADspf) {
    const Net net = load(repo("tests/decks/dspf_hier/post.sp"));
    EXPECT_EQ(steps(back(net, "", "out")), (Texts{"1 out < xtop top.out(in=in)"}));
    const SignalTraceInfo inside = back(net, "xtop", "xb1/mid");
    EXPECT_EQ(steps(inside)[0],
              "1 xtop.xb1/mid < xtop transistors(mxb1/xi0/mn1.g=xtop.n1) inverts");
    EXPECT_EQ(ends(inside), (Texts{"source 1: vin"}));
}

// A netlist without its PDK: the names of the subckts tell what the devices are.
TEST(QueryTraceSignal, DevicesByTheirNamesInAPdk) {
    TempFolder folder;
    const Net net = load_text(folder, "pdk",
                              "* pdk\n"
                              ".subckt buf a y vdd vss\n"
                              "x1 n a vss vss nch_svt_mac w=1u l=30n\n"
                              "x2 n a vdd vdd pch_svt_mac w=2u l=30n\n"
                              "x3 y n vss vss nch_svt_mac w=2u l=30n\n"
                              "x4 y n vdd vdd pch_svt_mac w=4u l=30n\n"
                              ".ends\n"
                              "xb a b vdd vss buf\n"
                              "vdd vdd 0 1\nvss vss 0 0\nva a 0 1\n");
    const SignalTraceInfo trace = back(net, "", "b");
    EXPECT_EQ(steps(trace), (Texts{"1 b < xb buf.y(a=a)"}));
    EXPECT_EQ(trace.caveats,
              (Texts{"the deck has no subckt and no card of `nch_svt_mac` (N transistor), "
                     "`pch_svt_mac` (P transistor): what they are is read from their names"}));
    EXPECT_EQ(steps(back(net, "xb", "n")), (Texts{"1 xb.n < xb transistors(x1.g=a) inverts"}));
}

// The state of a latch can be high while its input is low: each net of it has its own sense.
TEST(QueryTraceSignal, AWayThroughALatchSaysWhetherItInverts) {
    TempFolder folder;
    const string latch = "xt d m e en tg\nx1 m mb inv\nxk mb m inv\nxq mb q inv\nxqn m qn inv\n";
    const Net net = load_lines(folder, "sense",
                               latch + ".subckt both d e en q qn\n" + latch +
                                   ".ends\nxl d2 e en q2 qn2 both\n");
    const auto inverts = [&](const char* from, const char* to) {
        const SignalTraceInfo way = net.trace_signal("", from, way_to(to), all_page()).get();
        return !way.is_found ? "no way" : !way.has_sense ? "?" : way.inverts ? "yes" : "no";
    };
    EXPECT_STREQ(inverts("d", "m"), "no");
    EXPECT_STREQ(inverts("d", "mb"), "yes");
    EXPECT_STREQ(inverts("d", "q"), "no");
    EXPECT_STREQ(inverts("d", "qn"), "yes");
    EXPECT_STREQ(inverts("d2", "q2"), "no");
    EXPECT_STREQ(inverts("d2", "qn2"), "yes");
    // from a net of the latch that the next gate does not read
    EXPECT_STREQ(inverts("m", "q"), "no");
    EXPECT_STREQ(inverts("mb", "qn"), "no");
    EXPECT_EQ(net.trace_signal("", "m", way_to("q"), all_page()).get().caveats,
              (Texts{"`m` holds one state with `mb`: the way starts there"}));
}

// `y` goes up with one of the pins and down with the other.
TEST(QueryTraceSignal, ANetOnTwoPinsThatActInOppositeWays) {
    TempFolder folder;
    const Net net = load_lines(folder, "pins",
                               ".subckt and_bar a bn y\nx1 a an inv\nx2 an bn y nr2\n.ends\n"
                               "x1 n n y and_bar\nx2 k 0 z and_bar\n");
    const SignalTraceInfo way = net.trace_signal("", "n", way_to("y"), all_page()).get();
    EXPECT_TRUE(way.is_found);
    EXPECT_FALSE(way.has_sense);
    const SignalTraceInfo one = net.trace_signal("", "k", way_to("z"), all_page()).get();
    EXPECT_TRUE(one.has_sense && !one.inverts);
}

// What an analysis sweeps is no wire, though it is 0 V in the netlist.
TEST(QueryTraceSignal, ASourceThatIsSwept) {
    TempFolder folder;
    const string lines = "m1 d in 0 0 nch w=1u l=1u\nvd d 0 0\nvin in 0 'x'\n.param x=0\n";
    const Net swept = load_lines(folder, "swept", lines + ".dc vd 0 1 0.1\n.dc x 0 1 0.1\n");
    EXPECT_EQ(back(swept, "", "d").net, "d");
    EXPECT_EQ(back(swept, "", "in").net, "in");
    EXPECT_EQ(ends(back(swept, "", "in")), (Texts{"source 1: vin"}));
    const Net fixed = load_lines(folder, "fixed", lines + ".op\n");
    EXPECT_TRUE(fixed.trace_signal("", "d", {}, all_page())
                    .failed_with(QueryError::Kind::BadArgument));
}

// A cell of a transistor and its load is no transistor.
TEST(QueryTraceSignal, ALoadToAGlobalNetInACell) {
    TempFolder folder;
    const Net net = load_lines(folder, "load",
                               ".global vb\n"
                               ".subckt sense in out\nm1 out in 0 0 nch w=1u l=1u\n"
                               "r1 out vb 10k\n.ends\n"
                               ".subckt rf d g s b\nm1 d g s bi nch w=1u l=1u\nr1 b bi 50\n"
                               "r2 bi 0 1k\n.ends\n"
                               "x1 i o sense\nx2 o2 i 0 0 rf\nvb vb 0 1\n");
    EXPECT_EQ(net.net_summary("", "vb", all_page()).get().pins, 2u);
    const Texts rows = texts_of(net.level_info("", all_page()).get().lines.items);
    EXPECT_NE(std::find(rows.begin(), rows.end(), "x1 sense: in in=i; out out=o"), rows.end());
    EXPECT_NE(std::find(rows.begin(), rows.end(),
                        "x2 mosfet rf: pins d=o2, g=i, s=0, b=0"), rows.end());
}

// A line above names a node in an instance that a wire there joins to another one.
TEST(QueryTraceSignal, ANodeInAnInstanceBehindAWire) {
    TempFolder folder;
    const Net net = load_lines(folder, "inner",
                               ".subckt own y\nv0 alpha beta1 0\nx1 beta1 y inv\n.ends\n"
                               ".subckt port a\nv0 a b 0\n.ends\n"
                               ".subckt deep p\nx1 p port\nc1 x1.b 0 1p\n.ends\n"
                               "x1 y own\nvs x1.beta1 0 pulse 0 1 0 1n 1n 1n 2n\n"
                               "x2 in port\nvs2 x2.b 0 pulse 0 1 0 1n 1n 1n 2n\nx3 in z inv\n"
                               "xlong o deep\nr1 o 0 1k\n");
    EXPECT_EQ(ends(back(net, "", "y")), (Texts{"source 1: vs"}));
    EXPECT_EQ(ends(back(net, "", "z")), (Texts{"source 1: vs2"}));
    EXPECT_EQ(net.net_summary("", "x1.beta1", all_page()).get().pins, 5u);
    EXPECT_EQ(net.net_summary("", "in", all_page()).get().pins, 5u);
    EXPECT_EQ(net.net_summary("", "o", all_page()).get().pins, 4u);
    EXPECT_EQ(net.devices("", "", all_page(), {"x1.beta1"}).get().devices.total, 4u);
    // and the level names the net outside of it
    EXPECT_EQ(texts_of(net.level_info("xlong", all_page()).get().lines.items)[0],
              "c1 capacitor: pins 1=o, 2=0");
}

// Forward from a supply that is switched, and into the tap of a divider cell, as back from there
TEST(QueryTraceSignal, ForwardThroughARailAndATap) {
    TempFolder folder;
    const Net net = load_lines(folder, "rail",
                               ".subckt inv4 a y p n\nmn y a n n nch w=1u l=0.1u\n"
                               "mp y a p p pch w=2u l=0.1u\n.ends\n"
                               "x1 en rail vdd 0 inv4\nx2 in out rail 0 inv4\n"
                               ".subckt div a b\nr1 a n 1k\nr2 n b 1k\n.ends\n"
                               "x3 i top inv\nxd top bot div\nvb bot 0 0.5\n"
                               "m1 o xd.n 0 0 nch w=1u l=0.1u\n"
                               "m2 o xd.n vdd vdd pch w=1u l=0.1u\n");
    EXPECT_EQ(steps(ahead(net, "", "rail")), (Texts{"1 out < x2 inv4.y(p=rail)"}));
    EXPECT_EQ(steps(ahead(net, "", "i")),
              (Texts{"1 top < x3 inv.y(a=i) inverts", "2 xd.n < xd resistor(r1.1=top)",
                     "2 o < transistors(m1.g=xd.n) inverts"}));
}

// What only has the word of a device in its name is not known.
TEST(QueryTraceSignal, NamesThatOnlyLookLikeDevices) {
    TempFolder folder;
    const Net net = load_lines(folder, "names",
                               "x1 in ck q vdd 0 capture_ff\nx2 clk rst q2 foo_reset\n"
                               "x3 a b mimcap_2p0\nx4 a b 0 crtmom_rf\nx5 a b cap_mim_2f0\n"
                               "x6 a b res_high_po\nx7 a b 0 rnwres\nx8 a b vdd 0 k j decap\n");
    std::map<string, string> kinds;
    for (const LevelLine& line : net.level_info("", all_page()).get().lines.items) {
        kinds[line.name] = line.kind;
    }
    EXPECT_EQ(kinds["x1"] + kinds["x2"] + kinds["x8"], "instanceinstanceinstance");
    for (const char* name : {"x3", "x4", "x5"}) EXPECT_EQ(kinds[name], "capacitor") << name;
    for (const char* name : {"x6", "x7"}) EXPECT_EQ(kinds[name], "resistor") << name;
    EXPECT_EQ(ends(back(net, "", "q")), (Texts{"unknown 1: x1.n3"}));
}
