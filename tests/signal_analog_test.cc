// Signals through what is no gate: amplifiers, mirrors and loads, the taps of a divider, switched
// capacitors and charge pumps, pads; and the capacitors of an extraction, which are no way.
#include <gtest/gtest.h>

#include <map>
#include <string>

#include "signal_kit.h"

using namespace signal_kit;
using std::string;

namespace {

const char* const kOta = ".subckt ota inp inn out vb\n"
                         "m1 x inp t 0 nch\nm2 out inn t 0 nch\n"
                         "m3 x x vdd vdd pch\nm4 out x vdd vdd pch\nm5 t vb 0 0 nch\n.ends\n";

} // namespace

TEST(SignalAnalog, ThePortsOfAmplifiersAndLoads) {
    TempFolder folder;
    const Net net = load_lines(
        folder, "blocks",
        string(kOta) +
            // a pull-down at an input; one that nothing reads; two resistors that make a voltage
            ".subckt pulled en y\nr1 en 0 100k\nx1 en y inv\n.ends\n"
            ".subckt pull y\nr1 y vdd 10k\n.ends\n"
            ".subckt bias y\nr1 vdd y 10k\nr2 y 0 10k\n.ends\n"
            // a regulator: its output goes to its own amplifier
            ".subckt reg ref out vb\nxa fb ref g vb ota\nmp out g vdd vdd pch\n"
            "r1 out fb 100k\nr2 fb 0 100k\ncc g out 1p\n.ends\n"
            // mirrors: with a switch, and with cascodes
            ".subckt mirror in out en\nm0 in in s0 0 nch\nme s0 en 0 0 nch\n"
            "m1 out in s1 0 nch\nmf s1 en 0 0 nch\n.ends\n"
            ".subckt cascode in out\nm1 a a 0 0 nch\nm2 in in a 0 nch\n"
            "m3 b a 0 0 nch\nm4 out in b 0 nch\n.ends\n"
            // a pad: a driver that can let go, a pull-up with a switch, an input buffer
            ".subckt pad p in oe d pu\nxn d oe g nd2\nxo oe oeb inv\nxd d oeb dn nr2\n"
            "mn p dn 0 0 nch\nmp p g vdd vdd pch\nrp p px 50k\nmu px pu vdd vdd pch\n"
            "rs p pi 200\nxi pi ib inv\nxj ib in inv\n.ends\n"
            ".subckt shift in out vh\nxi in inb inv\nm1 x in 0 0 nch\nm2 y inb 0 0 nch\n"
            "m3 x y vh vh pch\nm4 y x vh vh pch\nm5 out y 0 0 nch\nm6 out y vh vh pch\n.ends\n"
            ".subckt cml inp inn outp outn vb\nr1 outn vdd 500\nr2 outp vdd 500\n"
            "m1 outn inp s1 0 nch\nm2 outp inn s2 0 nch\nra s1 t 50\nrb s2 t 50\n"
            "m3 t vb 0 0 nch\n.ends\n"
            "xa a1 y1 pulled\nxb b1 pull\nxc c1 bias\nxd ref out vb reg\nxe ib io en mirror\n"
            "xf ic id cascode\nxg p in oe d pu pad\nxh hi ho vdd33 shift\nxi ip in op on vb cml\n"
            "v33 vdd33 0 3.3\n");
    std::map<string, string> found = roles(net);
    EXPECT_EQ(found["xa"], "in en=a1; out y=y1");
    EXPECT_EQ(found["xb"], "inout y=b1");
    EXPECT_EQ(found["xc"], "out y=c1");
    EXPECT_EQ(found["xd"], "in ref=ref, vb=vb; out out=out");
    EXPECT_EQ(found["xe"], "in in=ib, en=en; out out=io");
    EXPECT_EQ(found["xf"], "in in=ic; out out=id");
    EXPECT_EQ(found["xg"], "in oe=oe, d=d, pu=pu; out in=in; inout p=p");
    EXPECT_EQ(found["xh"], "in in=hi; out out=ho; supply vh=vdd33");
    EXPECT_EQ(found["xi"], "in inp=ip, inn=in, vb=vb; out outp=op, outn=on");
    EXPECT_EQ(steps(back(net, "", "out")),
              (Texts{"1 out < xd transistors(mp.g=xd.g) inverts",
                     "2 xd.g < xd.xa ota.out(inp=xd.fb, inn=ref, vb=vb)",
                     "3 xd.fb < xd resistor(r1.1=out)"}));
}

// A resistor DAC: the reference makes the taps, and the switches take them. They are no pull-down.
TEST(SignalAnalog, TheTapsOfADivider) {
    TempFolder folder;
    string lines = ".subckt dac ref out b0 b1 b2 b3\n"
                   "xr b0 b1 r0 r1 r2 r3 dec\nxc b2 b3 c0 c1 c2 c3 dec\n"
                   "r16 ref t15 1k\nr0 t0 0 1k\n";
    for (int k = 1; k < 16; ++k) {
        lines += "r" + std::to_string(k) + " t" + std::to_string(k) + " t" +
                 std::to_string(k - 1) + " 1k\n";
    }
    for (int k = 0; k < 16; ++k) {
        lines += "mr" + std::to_string(k) + " t" + std::to_string(k) + " r" +
                 std::to_string(k % 4) + " m" + std::to_string(k / 4) + " 0 nch\n";
    }
    for (const char* k : {"0", "1", "2", "3"}) {
        lines += string("mc") + k + " m" + k + " c" + k + " o 0 nch\n";
    }
    lines += "xb o on inv\nxo on out inv\n.ends\n"
             ".subckt dec a b s0 s1 s2 s3\n"
             "xa a an inv\nxb b bn inv\n"
             "x0 an bn n0 nd2\nx1 a bn n1 nd2\nx2 an b n2 nd2\nx3 a b n3 nd2\n"
             "xy0 n0 s0 inv\nxy1 n1 s1 inv\nxy2 n2 s2 inv\nxy3 n3 s3 inv\n.ends\n"
             "xdac ref out b0 b1 b2 b3 dac\nvref ref 0 0.5\n";
    const Net net = load_lines(folder, "dac", lines);
    EXPECT_EQ(roles(net)["xdac"], "in ref=ref, b{0..3}=b{0..3}; out out=out");
    EXPECT_EQ(steps(back(net, "xdac", "o")),
              (Texts{"1 xdac.o < xdac pass transistor(mr{4*i+j}.d=xdac.t{4*i+j}, "
                     "mr{4*i+j}.g=xdac.r{j}, mc{i}.g=xdac.c{i}) for i=0..3, j=0..3",
                     "2 xdac.t{i} < xdac resistor(r16.1=ref) for i=0..15",
                     "2 xdac.r0 < xdac.xr dec.s0(a=b0, b=b1) inverts",
                     "2 xdac.c0 < xdac.xc dec.s0(a=b2, b=b3) inverts",
                     "2 xdac.r{i} < xdac.xr dec.s{i}(a=b0, b=b1) for i=1..3",
                     "2 xdac.c{i} < xdac.xc dec.s{i}(a=b2, b=b3) for i=1..3"}));
    // one of the switched nets, which is inside the stage of `o`
    EXPECT_EQ(steps(back(net, "xdac", "m1"))[0],
              "1 xdac.m1 < xdac pass transistor(mr{i}.d=xdac.t{i}, mr{i}.g=xdac.r{i-4}) "
              "for i=4..7");
}

// A net that only switches lead to follows what is behind a capacitor.
TEST(SignalAnalog, SwitchedCapacitors) {
    TempFolder folder;
    string lines = kOta;
    for (int k = 0; k < 12; ++k) { // (more than a few, and not equal)
        const string n = std::to_string(k);
        lines += "xd" + n + " d[" + n + "] bn" + n + " inv\n" + "cd" + n + " top bn" + n + " " +
                 std::to_string(1 << k) + "f\n";
    }
    const Net net = load_lines(folder, "sar",
                               lines + "xs vin top smp smpn tg\nxq top vcm cmp vb ota\n"
                                       "vin vin 0 1\nvcm vcm 0 0.5\nvb vb 0 0.6\n"
                                       // an input with its bias behind a capacitor; its load
                                       "cin rf g 1p\nr1 vdd g 100k\nr2 g 0 50k\n"
                                       "ma dout g 0 0 nch\nrl vdd dout 10k\n"
                                       // an integrator
                                       "xi1 vin a p1 p1n tg\nxi2 b vcm p1 p1n tg\n"
                                       "xi3 a vcm p2 p2n tg\nxi4 b c p2 p2n tg\n"
                                       "cs a b 1p\ncf c io 2p\nxa vcm c io vb ota\n");
    EXPECT_EQ(steps(back(net, "", "cmp")),
              (Texts{"1 cmp < xq ota.out(inp=top, inn=vcm, vb=vb)",
                     "2 top < xs tg.y(a=vin, c=smp, cn=smpn)",
                     "2 top < capacitor(cd{i}.2=bn{i}) for i=0..11",
                     "3 bn{i} < xd{i} inv.y(a=d[{i}]) inverts for i=0..11"}));
    EXPECT_EQ(steps(ahead(net, "", "d[3]")), (Texts{"1 bn3 < xd3 inv.y(a=d[3]) inverts",
                                             "2 top < capacitor(cd3.2=bn3)",
                                             "3 cmp < xq ota.out(inp=top)"}));
    EXPECT_EQ(steps(back(net, "", "dout")), (Texts{"1 dout < transistors(ma.g=g) inverts",
                                            "2 g < capacitor(cin.1=rf)"}));
    EXPECT_EQ(ends(back(net, "", "dout")), (Texts{"undriven 1: rf"}));
    EXPECT_EQ(steps(ahead(net, "", "rf")), (Texts{"1 g < capacitor(cin.1=rf)",
                                           "2 dout < transistors(ma.g=g) inverts"}));
    // from `vin` to the output of the integrator, through both capacitors' nets
    const SignalTraceInfo way = net.trace_signal("", "io", way_to("vin"), all_page()).get();
    EXPECT_TRUE(way.is_found);
    EXPECT_EQ(steps(way), (Texts{"1 a < xi1 tg.y(a=vin)", "2 b < capacitor(cs.1=a)",
                                 "3 c < xi4 tg.y(a=b)", "4 io < xa ota.out(inn=c) inverts"}));
}

TEST(SignalAnalog, WhatAChargePumpMakes) {
    TempFolder folder;
    const Net net = load_lines(folder, "pump",
                               "md1 vdd vdd p1 0 nch\nmd2 p1 p1 p2 0 nch\nmd3 p2 p2 vpp 0 nch\n"
                               "c1 p1 ck 1p\nc2 p2 ckb 1p\ncl vpp 0 10p\nxk ck ckb inv\n"
                               "vck ck 0 pulse(0 1 0 1n 1n 5n 10n)\n"
                               "ml q in 0 0 nch\nmh q in vpp vpp pch\n"); // (a gate that it feeds)
    EXPECT_EQ(steps(back(net, "", "vpp")), (Texts{"1 vpp < pass transistor(md3.d=p2)",
                                           "2 p2 < pass transistor(md2.d=p1)",
                                           "2 p2 < capacitor(c2.2=ckb)",
                                           "3 p1 < capacitor(c1.2=ck)",
                                           "3 ckb < xk inv.y(a=ck) inverts"}));
    EXPECT_EQ(ends(back(net, "", "vpp")), (Texts{"source 1: vck"}));
}

// The capacitors of an extraction have odd values, and there are many.
TEST(SignalAnalog, TheCapacitorsOfWires) {
    TempFolder folder;
    string lines = ".subckt ch in out s sn\nx1 in a inv\nxt a b s sn tg\nx2 b out inv\n";
    for (int k = 0; k < 10; ++k) {
        lines += "c" + std::to_string(k) + (k % 2 == 0 ? " b in 0.12" : " a out 0.34") +
                 std::to_string(37 + k) + "f\n";
    }
    lines += ".ends\nxc in out s sn ch\nvin in 0 1\n";
    const Net net = load_lines(folder, "extracted", lines);
    const SignalTraceInfo trace = back(net, "xc", "b");
    EXPECT_EQ(steps(trace), (Texts{"1 xc.b < xc.xt tg.y(a=xc.a, c=s, cn=sn)",
                                                  "2 xc.a < xc.x1 inv.y(a=in) inverts"}));
    EXPECT_EQ(trace.caveats, (Texts{"in `ch` 10 capacitors are read as those of wires, from an "
                                    "extraction: no signal goes through them"}));
    const LevelInfo level = net.level_info("xc", all_page()).get();
    EXPECT_EQ(level.wire_capacitors, 10u);
    EXPECT_EQ(level.all_lines, 3u);
}
