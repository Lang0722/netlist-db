// The tools that follow connections: circuit_net and circuit_trace.
#include <gtest/gtest.h>

#include <string>

#include "agent_kit.h"

using namespace agent_kit;
using std::string;

namespace {

string signals_deck() { return repo("tests/decks/signals.sp"); }
string calibre_deck() { return repo("tests/decks/asap7_extracted.sp"); }

// An inverter whose supplies are no ports
const string kInverter =
    ".subckt inv a y\nm1 y a 0 0 nch w=1u l=100n\nm2 y a vdd! vdd! pch w=1u l=100n\n.ends\n";

// A question about a net, in the level `path` if that is not empty
string asked(const string& net, const string& path = "") {
    return R"({"net":")" + net + (path.empty() ? "" : R"(","path":")" + path) + "\"}";
}

// The numbered lines of a trace
Texts steps_of(const string& trace) {
    Texts steps;
    for (const string& line : lines_of(trace)) {
        if (!line.empty() && line[0] >= '0' && line[0] <= '9') steps.push_back(line);
    }
    return steps;
}

} // namespace

// ----------------------------------------------------------------- circuit_net

TEST(AgentNet, EachPinWithItsDevice) {
    Desk desk(example());
    const string text = desk.say("net", asked("XLDO.gate"));
    EXPECT_EQ(text, "XLDO.gate, all that is on it in all levels:\n"
                    "Drains, sources, supplies (3):\n"
                    "  XLDO.XAMP.MN2 d: d=out g=inn s=tail b=vss nch w=10u l=200n\n"
                    "  XLDO.XAMP.MP4 d: d=out g=mirror s=vdd b=vdd pch w=6u l=500n\n"
                    "  XLDO.XAMP.MPD d: d=out g=pdb s=vdd b=vdd pch w=2u l=100n\n"
                    "Gates (1):\n"
                    "  XLDO.MPASS g: d=vout g=gate s=vin b=vin pch w=50u l=200n m=16");
    // the same net by other names: in the cell, in the block below, as an output of the simulator
    EXPECT_EQ(desk.say("net", asked("gate", "ldo")), text);
    EXPECT_EQ(desk.say("net", asked("out", "XLDO.XAMP")), text);
    EXPECT_EQ(desk.say("net", asked("V(xldo.gate)")), text);
    // (of bulks the names are enough: their sources are above, most often)
    EXPECT_PARTS(desk.say("net", asked("vcore")), "\n  XLDO.CFF 1: vout vfb c=2p\n",
                 "\nBulks (17): XOSC.XEN.MPA b (pmos), ");
}

TEST(AgentNet, ItsVoltageAndTheOperatingPointOfItsDevices) {
    Desk desk(example(), example_listing());
    const string text = desk.say("net", asked("XLDO.gate"));
    EXPECT_PARTS(text, "\n  XLDO.MPASS g: d=vout g=gate s=vin b=vin pch w=50u l=200n m=16 | "
                       "linear id=-396.1m vgs=-1.8 ");
    EXPECT_TRUE(ends_with(text, "\nVoltage in the operating point: 144.33u")) << text;
}

TEST(AgentNet, OfALargeOneHowMuchOfWhatAndWhere) {
    Desk desk(example());
    const string text = desk.say("net", asked("gnd"));
    EXPECT_PARTS(text, "0 (ground), 49 pins in all levels:\n",
                 // what is few is still told one by one
                 "\nResistors, capacitors and others (4):\n  COUT 2: vcore 0 c=1n\n",
                 "\nNot one by one: 20 drains, sources, supplies; 25 bulks.\n",
                 "\nBy model and pin:\n  24 nch b, as XLDO.XBIAS.MN1\n",
                 "\nOn gates, registers and other small cells:\n  3 inv vss, as XDIV.XCKB\n",
                 "\nWhat has the most pins on it in the top level:\n  XDIV div2 vss: 18 pins\n",
                 "circuit_devices with net=NAME lists the devices");

    // The rows go on behind the first 40
    string blocks;
    for (int k = 0; k < 45; ++k) {
        const string n = std::to_string(k);
        blocks += "r" + n + "a n" + n + "x 0 1k\nc" + n + "q 0 m" + n + "y 1p\n";
    }
    const Written deck(blocks + "v1 n0x 0 1\n");
    Desk many(deck.path);
    EXPECT_PARTS(many.say("net", asked("0")), "0 (ground), 91 pins in all levels:\n",
                 "\n  45 resistor 2, as r0a\n  45 capacitor 1, as c0q\n",
                 "\n  r{i}a resistor 2 for i=0..44 (45 of them): 1 pin each\n");
}

TEST(AgentNet, NetsOfAllLevelsInANetlistOfVirtuoso) {
    Desk desk(virtuoso());
    EXPECT_PARTS(desk.say("net", asked("gnd!")), "0 (ground), all that is on it in all levels:\n",
                 "\n  xi1<1>.mm0 s: d=y g=a s=0 b=0 nch l=30n w=300n m=1\n");
    EXPECT_PARTS(desk.say("net", asked("vdd!")),
                 "vdd! (global), all that is on it in all levels:\n", ", xi1<1>.mm1 b (pmos)");
    EXPECT_EQ(desk.say("net", asked("/I0/net3")), desk.say("net", asked("xi0.net3")));
}

// A source of 0 V is a device between two nets, and each of them has only what is drawn on it: an
// ammeter in a supply, or a ground with a name of its own. A signal goes through it
TEST(AgentNet, ASourceOfZeroVolts) {
    const string deck =
        ".subckt inv a y vdd vss\nmp y a vdd vdd pch w=2u l=100n\nmn y a vss vss nch w=1u l=100n\n"
        ".ends\nvvss vss 0 0\nvam vdd vddi 0\nvvdd vdd 0 1.8\nvin n0 0 0.5\n";
    const auto row = [](const string& k, const string& next) {
        return "x" + k + " n" + k + " n" + next + " vddi vss inv\nc" + k + " n" + k + " 0 1f";
    };
    Desk few(Written(deck + many(1, row) + "vprobe n1 n1q 0\nx1 n1q n2 vddi vss inv\n").path);
    EXPECT_EQ(few.say("net", asked("0")),
              "0 (ground), all that is on it in all levels:\n"
              "Drains, sources, supplies (3):\n"
              "  vvss 2: vss 0 dc=0\n  vvdd 2: vdd 0 dc=1.8\n  vin 2: n0 0 dc=500m\n"
              "Resistors, capacitors and others (1):\n  c0 2: n0 0 c=1f");
    EXPECT_EQ(few.say("net", asked("vdd")), "vdd, all that is on it in all levels:\n"
                                            "Drains, sources, supplies (2):\n"
                                            "  vam 1: vdd vddi dc=0\n  vvdd 1: vdd 0 dc=1.8");
    EXPECT_PARTS(few.say("net", asked("vss")), "vss, all that is on it in all levels:\n",
                 "\n  vvss 1: vss 0 dc=0\n  x0.mn s: ", "\nBulks (2): x0.mn b (nmos), x1.mn b ");
    EXPECT_PARTS(few.say("trace", asked("n2")),
                 "What decides n2, 2 steps:\n1 n2 by x1 y (inv), inverted, from a=n1\n"
                 "2 n1 by x0 y (inv), inverted, from a=n0\n");
    EXPECT_PARTS(few.say("trace", asked("vddi")), "\n  sources (1): vvdd\n(vddi is one net with ");

    Desk large(Written(deck + many(45, row)).path);
    EXPECT_PARTS(large.say("net", asked("0")), "0 (ground), 48 pins in all levels:\n",
                 "\nBy model and pin:\n  45 capacitor 2, as c0\n  3 vsource 2, as vvss\nWhat ");
    EXPECT_PARTS(large.say("net", asked("vss")), "vss, 91 pins in all levels:\n",
                 "\n  x{i} inv vss for i=0..44 (45 of them): 2 pins each\n");
}

// The first lines of a CDL file have the nets of all levels in a comment
TEST(AgentNet, GlobalNetsOfAFileThatOnlyDefinesCells) {
    const Written deck("*.GLOBAL vdd! gnd!\n" + kInverter +
                       ".subckt alone a y\nr1 a y 1k\n.ends\n"
                       ".subckt top a y\nx1 a n inv\nx2 n y inv\n.ends\n");
    Desk desk(deck.path);
    const string supply = desk.say("net", asked("vdd!")), ground = desk.say("net", asked("gnd!"));
    EXPECT_PARTS(supply, "vdd! (global) of top, all that is on it in all levels:\n",
                 "\nBulks (2): top.x1.m2 b (pmos), top.x2.m2 b (pmos)");
    EXPECT_PARTS(ground, "0 (ground) of top, all that is on it in all levels:\n",
                 "\nBulks (2): top.x1.m1 b (nmos), top.x2.m1 b (nmos)");
    // from a level that has it, one whose blocks have it, and another top cell
    for (const string path : {"top.x2", "top", "alone"}) {
        EXPECT_EQ(desk.say("net", asked("vdd!", path)), supply) << path;
    }
    EXPECT_EQ(desk.say("net", asked("0")), ground);
    EXPECT_EQ(desk.refuse("net", asked("vddd!")),
              "Nothing in the netlist is called vddd!. Similar names: vdd!");
}

TEST(AgentNet, WhatIsNoNet) {
    Desk desk(example());
    EXPECT_EQ(desk.refuse("net", asked("MN0", "XLDO.XAMP")), "MN0 is an element, not a net.");
    EXPECT_EQ(desk.refuse("net", asked("error_amp")), "error_amp is a cell or a level, not a net.");
    EXPECT_EQ(desk.refuse("net", asked("vout")),
              "Nothing in the netlist is called vout. Similar names: XLDO.vout, XOSC.out, "
              "XDIV.out, XLDO.XAMP.out");
    EXPECT_EQ(desk.refuse("net", asked("nix")), "Nothing in the netlist is called nix.");
    EXPECT_EQ(desk.refuse("net", R"({"net":"gnd","first":500})"), "The list has only 9 entries.");
}

// A net of the schematic is many nodes in an extraction. What is on all of them counts, and not the
// resistors and the capacitors of the wires
TEST(AgentNet, AnExtractionThatIsADspf) {
    Desk desk(deck_path("dspf_included"));
    const string text = desk.say("net", asked("out"));
    EXPECT_EQ(text, "out, all that is on it in all levels, but for the wires of an extraction:\n"
                    "Drains, sources, supplies (2):\n"
                    "  xi.MN1 d: d=MN1:D g=MN1:G s=VSS b=VSS nch W=1u L=100n\n"
                    "  xi.MP1 d: d=MP1:D g=MP1:G s=VDD b=VDD pch W=2u L=100n\n"
                    "Resistors, capacitors and others (1):\n"
                    "  rload 1: out 0 r=1meg\n"
                    "Pieces that the wires of an extraction join, in xi: Y, MN1:D, MP1:D\n"
                    "Its wires in deck.sp, as Y of xi: total capacitance 800aF, 2 resistors with "
                    "40 Ohm together, 1 capacitor with 500aF together");
    EXPECT_EQ(desk.say("net", asked("xi.MN1:D")), text); // (by the name of a piece)
    EXPECT_EQ(desk.say("net", asked("vdd")),
              "vdd, all that is on it in all levels:\n"
              "Drains, sources, supplies (2):\n"
              "  vdd 1: vdd 0 dc=1\n"
              "  xi.MP1 s: d=MP1:D g=MP1:G s=VDD b=VDD pch W=2u L=100n\n"
              "Bulks (1): xi.MP1 b (pmos)");
    // In one of a whole block the names of the blocks are in those of the devices and the nets
    Desk block(repo("tests/decks/dspf_hier/post.sp"));
    EXPECT_PARTS(block.say("net", asked("xtop.n1")), "\n  xtop.MXB0/XI1/MN1 d: ",
                 "\n  xtop.MXB1/XI0/MN1 g: ", "\n  xtop.MXB1/XI0/MP1 g: ",
                 "\nIts wires in top.dspf, as n1 of xtop: total capacitance 1fF, ");
}

// The netlist is the one of the schematic, and the simulator puts the wires of a DSPF into it
TEST(AgentNet, WiresOfADspfBesideTheNetlist) {
    Desk desk(deck_path("dspf_backannot"));
    const string text = desk.say("net", asked("out"));
    EXPECT_PARTS(text, "out, all that is on it in all levels:\n",
                 "\n  xi.MN1 d: d=Y g=A s=VSS b=VSS nch W=1u L=100n\n");
    EXPECT_TRUE(ends_with(text, "\nIts wires in inv.dspf, as Y of xi: total capacitance 800aF, 2 "
                                "resistors with 40 Ohm together, 1 capacitor with 500aF together"))
        << text;
    Desk block(repo("tests/decks/dspf_hier/pre.sp"));
    EXPECT_PARTS(block.say("net", asked("xtop.XB0.mid")),
                 "\nIts wires in top.dspf, as XB0/mid of xtop: total capacitance 2fF, ");
}

TEST(AgentNet, AnExtractionOfCalibre) {
    Desk desk(calibre_deck());
    const string cell = "INVx1_ASAP7_75t_R", text = desk.say("net", asked("Y", cell));
    EXPECT_EQ(text, "INVx1_ASAP7_75t_R.Y (pin), all that is on it in all levels, but for the "
                    "wires of an extraction:\n"
                    "Drains, sources, supplies (2):\n"
                    "  INVx1_ASAP7_75t_R.M0 d: d=N_M0_d g=N_M0_g s=VSS b=VSS nmos_rvt L=20n "
                    "W=81n nfin=3\n"
                    "  INVx1_ASAP7_75t_R.M1 d: d=N_M1_d g=N_M1_g s=VDD b=VDD pmos_rvt L=20n "
                    "W=81n nfin=3\n"
                    "Pieces that the wires of an extraction join, in INVx1_ASAP7_75t_R: Y, "
                    "N_M0_d, N_M1_d, N_Y_{7,8,11}\n"
                    "Its wires: 17 resistors, 10 capacitors with 192.5aF together");
    EXPECT_EQ(desk.say("net", asked("N_M0_d", cell)), text);
    // (a net that is whole, with capacitors of the wires of others on it)
    EXPECT_PARTS(desk.say("net", asked("VSS", cell)),
                 "\nBulks (1): INVx1_ASAP7_75t_R.M0 b (nmos)\n"
                 "Its wires: 15 capacitors with 242.8aF together");
}

TEST(AgentNet, ManyPinsOnTheWiresOfAnExtraction) {
    // No node has the name of the net: only its pieces tell it
    string cell = ".subckt reg vdd vss\n";
    for (int k = 0; k < 70; ++k) {
        const string n = std::to_string(k), piece = "N_clk_M" + n + "_g ";
        cell += "m" + n + " d" + n + " " + piece + "vss vss nch w=1u l=100n\n";
        cell += "r" + n + " N_clk_0 " + piece + std::to_string(10 + 0.37 * k) + "\n";
        cell += "c" + n + " " + piece + "vss " + std::to_string(1.1 + 0.013 * k) + "f\n";
    }
    const Written deck(cell + ".ends\nx1 vdd 0 reg\nx2 vdd 0 reg\nv1 vdd 0 1\n");
    Desk desk(deck.path);
    const string text = desk.say("net", asked("x1.clk"));
    EXPECT_PARTS(text, "x1.clk, 140 pins in all levels, with the capacitors of the wires of an "
                       "extraction:\nBy model and pin:\n  70 capacitor 1, as x1.c0\n"
                       "  70 nch g, as x1.m0\n"
                       "Wires join it with: x1.N_clk_M{0..69}_g, x1.N_clk_0 (70 resistors of an "
                       "extraction)\n");
    EXPECT_EQ(desk.say("net", asked("clk", "x1")), text);
    EXPECT_EQ(desk.say("net", asked("x1.N_clk_M5_g")), text);
}

// --------------------------------------------------------------- circuit_trace

TEST(AgentTrace, BackToWhatDecidesANet) {
    Desk desk(signals_deck());
    EXPECT_EQ(desk.say("trace", asked("wl[2]")),
              "What decides wl[2], 5 steps:\n"
              "1 wl[2] by xl1.xf2 q (ff), a register, from d=xl1.n[2] ck=xl1.cki\n"
              "2 xl1.n[2] by xl1.xn2 y (nd2), inverted, from a=w[2] b=en\n"
              "2 xl1.cki by xl1.xb2 y (inv), inverted, from a=xl1.ckb\n"
              "3 w[2] by xl0.xf2 q (ff), a register, from d=xl0.n[2] ck=xl0.cki\n"
              "3 xl1.ckb by xl1.xb1 y (inv), inverted, from a=ck\n"
              "It ends at:\n"
              "  registers, which keep their state (through_registers goes on behind them) (1): "
              "xl0.xf2.q\n"
              "  sources (2): ven, vck");
    const string on = desk.say("trace", R"({"net":"wl[2]","through_registers":true})");
    EXPECT_PARTS(on, "What decides wl[2], 8 steps:\n", "\n4 xl0.n[2] by xl0.xn2 y (nd2), ",
                 "\nIt ends at:\n  sources (3): ven, vck, vin2");
    // through transistors, a supply and a divider
    Desk ldo(example());
    EXPECT_EQ(ldo.say("trace", asked("vcore")),
              "What decides vcore, 3 steps:\n"
              "1 vcore by transistors in XLDO, inverted, from MPASS.g=XLDO.gate\n"
              "2 XLDO.gate by XLDO.XAMP out (error_amp), from inp=XLDO.vfb inn=vref "
              "vbn=XLDO.vbn pd=pd\n"
              "3 XLDO.vfb by resistor in XLDO, from R1.1=vcore\n"
              "It ends at:\n"
              "  sources (2): VREF, VPD\n"
              "  nets that only supplies decide (1): XLDO.vbn\n"
              "Supplies of what is on the way: vin");
}

// An X line with one net, whose cell the netlist does not have. (A build with the checks of the
// library ended here)
TEST(AgentTrace, ASupplyWithABondPad) {
    const Written deck("xvddpad vdda bondpad\nmp1 vdda en vdd vdd pch w=100u l=100n\nv1 vdd 0 1\n"
                       "ven en 0 0\n.model pch pmos\n.end\n");
    Desk desk(deck.path);
    EXPECT_PARTS(desk.say("trace", asked("vdda")), "What decides vdda, ", "mp1");
}

TEST(AgentTrace, ForwardToWhatFollowsANet) {
    Desk desk(signals_deck());
    EXPECT_EQ(desk.say("trace", R"({"net":"in[2]","direction":"forward"})"),
              "What follows in[2], 2 steps:\n"
              "1 xl0.n[2] by xl0.xn2 y (nd2), inverted, from a=in[2]\n"
              "2 w[2] by xl0.xf2 q (ff), a register, from d=xl0.n[2]\n"
              "It ends at:\n"
              "  the inputs of registers (through_registers goes on behind them) (1): xl0.xf2.d");
    EXPECT_PARTS(desk.say("trace", R"({"net":"ck","direction":"forward","depth":2})"),
                 "What follows ck, 4 steps:\n",
                 "\nIt ends at:\n  not followed further (depth) (2): xl0.cki, xl1.cki");
    EXPECT_EQ(desk.refuse("trace", R"({"net":"vdd","direction":"forward"})"),
              "vdd is a supply: it goes to every gate that it feeds (circuit_net says what is on "
              "it)");
    EXPECT_PARTS(desk.refuse("trace", R"({"net":"ck","direction":"sideways"})"),
                 "direction is back, to what decides the net, or forward");
}

TEST(AgentTrace, TheWayFromOneNetToAnother) {
    Desk desk(signals_deck());
    const string way = desk.say("trace", R"({"net":"in[2]","to":"out[2]"})");
    EXPECT_EQ(lines_of(way).front(), "The way from in[2] to out[2], 6 steps:");
    EXPECT_EQ(steps_of(way).back(), "6 out[2] by xram.xs2 y (inv), inverted, from a=xram.blb[2]");
    // whichever of the two comes first
    EXPECT_EQ(desk.say("trace", R"({"net":"out[2]","to":"in[2]"})"), way);
    EXPECT_EQ(desk.say("trace", R"({"net":"xl0.ckb","to":"ck"})"),
              "The way from ck to xl0.ckb, 1 step; xl0.ckb goes down when ck goes up:\n"
              "1 xl0.ckb by xl0.xb1 y (inv), inverted, from a=ck");
    EXPECT_EQ(desk.say("trace", R"({"net":"out[0]","to":"vreg"})"),
              "No signal gets from out[0] to vreg, or from vreg to out[0], not even through "
              "registers.");
    EXPECT_EQ(desk.say("trace", R"({"net":"in[2]","to":"out[2]","depth":3})"),
              "No signal gets from in[2] to out[2], or from out[2] to in[2], within 3 steps.");
    EXPECT_EQ(desk.refuse("trace", R"({"net":"ck","to":"ck"})"), "The two names are of one net");
}

TEST(AgentTrace, FromANetOfALevel) {
    Desk desk(signals_deck());
    const string text = desk.say("trace", asked("q", "xl0.xf0"));
    // (of the level that was asked for the transistors count, and not the register that it is)
    EXPECT_PARTS(text, "What decides w[0], 7 steps:\n1 w[0] by xl0.xf0.xs1 y (inv), a register ",
                 "\n3 xl0.n[0] by xl0.xn0 y (nd2), inverted, from a=in[0] b=en\n");
    desk.level = "xl0.xf0"; // it is the one that is open
    EXPECT_EQ(desk.say("trace", asked("q")), text);
    // A full name is one of the whole circuit, whatever is open
    EXPECT_PARTS(desk.say("trace", asked("xl0.n[0]")),
                 "What decides xl0.n[0], 1 step:\n1 xl0.n[0] by xl0.xn0 y (nd2), ");
}

// In a block xi0 that has an instance xi0 itself, a full name is still the full name
TEST(AgentTrace, AnInstanceInOneOfTheSameName) {
    const Written deck(kInverter + ".subckt buf a y\nxi0 a n inv\nxi1 n y inv\n.ends\n"
                                   ".subckt blk a y\nxi0 a n buf\nxi1 n y buf\n.ends\n"
                                   ".global vdd!\nxi0 in out blk\nv1 vdd! 0 1\nv2 in 0 1\n");
    Desk desk(deck.path);
    EXPECT_PARTS(desk.say("trace", R"({"net":"in","to":"n","path":"xi0"})"),
                 "The way from in to xi0.n, 1 step; xi0.n goes up when in goes up:\n"
                 "1 xi0.n by xi0.xi0 y (buf), from a=in");
    EXPECT_PARTS(desk.say("trace", asked("n", "xi0.xi0")),
                 "What decides xi0.xi0.n, 1 step:\n"
                 "1 xi0.xi0.n by xi0.xi0.xi0 y (inv), inverted, from a=in\n");
}

// A net of all levels is the same one in each of them
TEST(AgentTrace, AGlobalNetAskedFromABlock) {
    const Written deck(".global clk! vdd!\n" + kInverter +
                       ".subckt pass d q\nm1 q clk! d 0 nch w=1u l=100n\n.ends\n"
                       "xck ckin clk! inv\nx1 d q pass\nv1 vdd! 0 1\nv2 ckin 0 1\n");
    Desk desk(deck.path);
    const string text = desk.say("trace", asked("clk!"));
    EXPECT_PARTS(text,
                 "What decides clk!, 1 step:\n1 clk! by xck y (inv), inverted, from a=ckin\n");
    EXPECT_EQ(desk.say("trace", asked("clk!", "x1")), text);
    EXPECT_PARTS(desk.say("trace", R"({"net":"clk!","to":"ckin","path":"x1"})"),
                 "The way from ckin to clk!, 1 step; clk! goes down when ckin goes up:\n");
}

TEST(AgentTrace, NamesOfVirtuosoAndCellsWithoutATopLevel) {
    Desk desk(virtuoso());
    EXPECT_PARTS(desk.say("trace", asked("q<0>")),
                 "\n1 q<0> by xi1<0> y (inv), inverted, from a=net10\n"
                 "2 net10 by xi0 outn (strongarm), a register, from clk=clk inn=vin inp=vip\n");
    EXPECT_EQ(desk.say("trace", asked("/I0/net3")), desk.say("trace", asked("xi0.net3")));
    EXPECT_PARTS(desk.say("trace", asked("vdd!")), "\nIt ends at:\n  sources (1): v3");
    Desk cells(calibre_deck()); // after the layout, as in the schematic
    EXPECT_PARTS(cells.say("trace", asked("Y", "INVx1_ASAP7_75t_R")),
                 "What decides INVx1_ASAP7_75t_R.Y, 1 step:\n"
                 "1 INVx1_ASAP7_75t_R.Y by transistors in INVx1_ASAP7_75t_R, inverted, from "
                 "M0.g=INVx1_ASAP7_75t_R.A\n"
                 "It ends at:\n  ports of the top cell (1): INVx1_ASAP7_75t_R.A\n",
                 "\n(The deck has no subckt and no card of nmos_rvt (N transistor)");
}

TEST(AgentTrace, ManySteps) {
    string chain = ".subckt inv a y\nmn y a 0 0 nch w=1u l=1u\nmp y a vdd vdd pch w=1u l=1u\n"
                   ".ends\n.global vdd\nv1 vdd 0 1\nv2 a0x 0 1\n";
    // (the numbers go up and down: so the steps are no row of a pattern)
    const auto net = [](int k) { return "a" + std::to_string(k * 7 % 251) + "x"; };
    for (int k = 0; k < 250; ++k) {
        chain += "xi" + std::to_string(k * 11 % 251) + "u " + net(k) + " " + net(k + 1) + " inv\n";
    }
    const Written deck(chain);
    Desk desk(deck.path);
    const string last = net(250), ask = R"({"net":")" + last + R"(","depth":1000)";
    const string head = desk.say("trace", ask + "}");
    EXPECT_PARTS(head, "What decides " + last +
                           ", 250 steps; here are the rows 1 to 100 of 250:\n1 " + last + " by ");
    EXPECT_EQ(steps_of(head).size(), 100u);
    const string rest = desk.say("trace", ask + R"(,"first":201})");
    EXPECT_PARTS(rest, "; here are the rows 201 to 250 of 250:\n201 ",
                 "\nIt ends at:\n  sources (1): v2");
    EXPECT_EQ(steps_of(rest).size(), 50u);
    EXPECT_EQ(desk.refuse("trace", ask + R"(,"first":251})"), "The list has only 250 entries.");
    EXPECT_PARTS(desk.say("trace", asked(last)), ", 20 steps:\n",
                 "\nIt ends at:\n  not followed further (depth) (1): ");
}
