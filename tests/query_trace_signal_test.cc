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

Texts steps(const SignalTraceInfo& trace) { return texts_of(trace.steps.items); }
Texts ends(const SignalTraceInfo& trace) { return texts_of(trace.ends); }

SignalTraceInfo back(const Net& net, const string& scope, const string& name) {
    return net.trace_signal(scope, name, {}, all_page()).get();
}
SignalTraceInfo ahead(const Net& net, const string& scope, const string& name) {
    return net.trace_signal(scope, name, forward(), all_page()).get();
}

} // namespace

// --------------------------------------------------------------- a small chip

TEST(QueryTraceSignal, BackToWhatDecidesANet) {
    const Net chip = load_chip();
    const SignalTraceInfo trace = back(chip, "", "out[2]");
    EXPECT_EQ(trace.net, "out[2]");
    EXPECT_EQ(trace.direction, "back");
    // an inverter, the bit line with its precharge and its cells, and the registers of the word lines
    EXPECT_EQ(steps(trace),
              (Texts{"1 out[2] < xram.xs2 inv.y(a=xram.blb[2]) inverts",
                     "2 xram.blb[2] < xram transistors(mq2.g=pc) inverts",
                     "2 xram.blb[2] < xram.xc{i}_2 bit.blb(bl=xram.bl[2], wl=wl[{i}]) register for i=0..3",
                     "3 wl[{i}] < xl1.xf{i} ff.q(d=xl1.n[{i}], ck=xl1.cki) register for i=0..3"}));
    EXPECT_EQ(trace.all_steps, 10u);
    EXPECT_EQ(ends(trace), (Texts{"register 8: xram.xc{0..3}_2.blb, xl1.xf{0..3}.q", "source 1: vpc"}));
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
                     "4 xldo.fb < xldo transistors(mpass.g=xldo.g) inverts"}));
    EXPECT_EQ(ends(trace), (Texts{"source 2: vref, vb"}));
}
