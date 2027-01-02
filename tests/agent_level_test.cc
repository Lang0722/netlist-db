// The tools that tell what is there: circuit_overview, circuit_level, circuit_find and
// circuit_text.
#include <gtest/gtest.h>

#include <string>

#include "agent/part.h"
#include "agent_kit.h"

using namespace agent_kit;
using std::string;

namespace {

// `make(k)` for each k below `n`, a line each
template <class F>
string many(int n, const F& make) {
    string text;
    for (int k = 0; k < n; ++k) text += make(std::to_string(k), std::to_string(k + 1)) + "\n";
    return text;
}

// The devices of a PDK are cells, with values of the layout on each line
const string kLayout = " ad=36e-15 as=36e-15 pd=980e-9 ps=980e-9 nrd=0.1 nrs=0.1 sa=90e-9 sb=90e-9";
string pdk_cell(const string& x) {
    return ".subckt " + x +
           "ch_mac d g s b l=30n w=100n multi=1 ad=0 as=0 pd=0 ps=0 nrd=0 nrs=0 "
           "sa=0 sb=0\nm1 d g s b " +
           x + "ch l=l w=w\n.ends\n.model " + x + "ch " + x + "mos level=1\n";
}
const Files kPdk = {{"pdk.lib", "* pdk\n.lib tt\n" + pdk_cell("n") + pdk_cell("p") + ".endl tt\n"}};
const string kWithPdk =
    ".lib 'pdk.lib' tt\n.option post scale=1\n.param wn=400n\n"
    ".subckt inv a y vdd vss wp='2*wn'\n"
    "xmn y a vss vss nch_mac l=30e-9 w=wn multi=1" +
    kLayout +
    "\n"
    "xmp y a vdd vdd pch_mac l=30n w='wp*1.5' multi=2" +
    kLayout +
    "\n.ends\n"
    "xi0 a b vdd 0 inv\nxi1 b c vdd 0 inv wp=3u sa=2\n.temp 85\n.end\n";

} // namespace

// ------------------------------------------------------------------ overview

TEST(AgentOverview, WhatANetlistIs) {
    Desk desk(example());
    const string text = desk.say("overview");
    EXPECT_PARTS(text, "Netlist: " + example(), "\n50 transistors, 8 cells. Devices: 3 capacitor, ",
                 "\n84 XLDO vin=vin vout=vcore vref=vref pd=pd vss=0 ldo\n",
                 "\n83 VEN en 0 pwl(0 0 1n 0 1.1n 1.2)\n",
                 "\ninv: 2 transistors, used 13 times, first at XOSC.XI2\n",
                 "\n.tran 10p 40n (ldo.sp:92)\n", "\nOptions: scale=1, post\n",
                 "\nParameters: vsup=1.8, vref=0.6\n",
                 "\nNo operating point of a simulation is shown.\n",
                 "\nChecks: 0 errors, 2 warnings, 0 notes");
    Desk simulated(example(), example_listing());
    EXPECT_PARTS(simulated.say("overview"),
                 "\nOperating point: " + example_listing() + ", 25 °C, power 713.2m W");
}

TEST(AgentOverview, TheCornerAndTheFilesOfAPdk) {
    const Written deck(kWithPdk, kPdk);
    Desk desk(deck.path);
    EXPECT_PARTS(desk.say("overview"), "\nIt includes 1 file: pdk.lib\n",
                 "\n4 transistors, 1 cell. Devices: 2 nch_mac, 2 pch_mac\n",
                 "\n9 xi0 a=a y=b vdd=vdd vss=0 inv\n",
                 // (of a block all values are told)
                 "\n10 xi1 a=b y=c vdd=vdd vss=0 inv wp=3u sa=2\n",
                 "\nSections of libraries (the corner): tt of " + deck.folder.file("pdk.lib") +
                     " (deck.sp:2)\n",
                 "\nOptions: post, scale=1\n", "\nTemperature: 85 °C\n", "\nParameters: wn=400n\n");
}

TEST(AgentOverview, AFileThatOnlyDefinesCells) {
    Desk desk(repo("tests/decks/async_sync_dff.cdl"));
    EXPECT_PARTS(desk.say("overview"), "\nThe file only defines cells. Its top cells:\n");
}

TEST(AgentOverview, ResultsBesideTheNetlistAndRunsOfAlter) {
    const Written deck("r1 a 0 1k\nv1 a 0 1\n.op\n.alter\nr1 a 0 2k\n.alter\nr1 a 0 3k\n.end\n",
                       {{"deck.tr0", string(1030, 'x')}, {"deck.tr1", "x"}, {"tb.raw", "x"}});
    EXPECT_PARTS(Desk(deck.path).say("overview"),
                 "\nResults of a simulation, beside the netlist: deck.tr0 to deck.tr1 (2 files, up "
                 "to 1.03 kB)\n",
                 "\nResults of other files in this folder: tb.raw\n", "\n2 .alter blocks change ");
}

// --------------------------------------------------------------------- level

TEST(AgentLevel, TheElementsWithTheirNetsAndValuesAndWhatHasToMatch) {
    Desk desk(example());
    EXPECT_EQ(desk.say("level", R"({"path": "xldo.xamp"})"),
              "XLDO.XAMP is an instance of the cell error_amp (ldo.sp:59): 9 transistors; the "
              "circuit has it once.\n"
              "Ports in their order: inp = XLDO.vfb (in), inn = vref (in), out = XLDO.gate (out), "
              "vbn = XLDO.vbn (in), pd (in), vdd = vin (supply), vss = 0 (supply)\n"
              "Elements, with their lines:\n"
              "60 MN0 d=tail g=vbn s=vss b=vss nch w=4u l=500n m=2\n"
              "61 MN1 d=mirror g=inp s=tail b=vss nch w=10u l=200n\n"
              "62 MN2 d=out g=inn s=tail b=vss nch w=10u l=200n\n"
              "63 MP3 d=mirror g=mirror s=vdd b=vdd pch w=6u l=500n\n"
              "64 MP4 d=out g=mirror s=vdd b=vdd pch w=6u l=500n\n"
              "65 XPDB a=pd y=pdb vdd=vdd vss=vss inv\n"
              "66 MPD d=out g=pdb s=vdd b=vdd pch w=2u l=100n\n"
              "67 MPD2 d=mirror g=pd_n s=vdd b=vdd pch w=2u l=100n\n"
              "To match: Current mirror MP3 : MP4 = 1 : 1; Differential pair MN1, MN2 (the same "
              "size)\n"
              "Checks here:\n"
              "warning: The gate of MPD2 is open. Its net pd_n has no other connection. "
              "[XLDO.XAMP.MPD2, cell error_amp, ldo.sp:67]");
    EXPECT_PARTS(desk.say("level", R"({"path": "inv"})"),
                 "XOSC.XI2 is an instance of the cell inv (ldo.sp:12): 2 transistors each, and 13 "
                 "copies in the circuit, 11 of them with these parameters.\n",
                 "\nParameters: wn=1u (default), wp=2u (default)\n");
    const string last = desk.say("level", R"({"path": "XLDO", "first": 6})");
    EXPECT_PARTS(last, "\nElements, 6 to 6 of 6, with their lines:\n76 CFF ");
    EXPECT_TRUE(ends_with(
        last, "\nChecks in it and in all levels below: 1 (circuit_checks with this path)"));
    EXPECT_TRUE(ends_with(desk.say("level"), "\nChecks of the whole netlist: 2 (circuit_checks)"));
    EXPECT_EQ(desk.refuse("level", R"({"path": "XLDO", "first": 7})"),
              "The list has only 6 entries.");
    // without a path it is the one that is open in the window
    const string amplifier = desk.say("level", R"({"path": "XLDO.XAMP"})");
    desk.level = "XLDO.XAMP";
    EXPECT_EQ(desk.say("level"), amplifier);
}

TEST(AgentLevel, WithAnOperatingPoint) {
    Desk desk(example(), example_listing());
    EXPECT_PARTS(desk.say("level", R"({"path": "XLDO"})"),
                 "\nElements, with their lines, and behind | the operating point of ldo.lis:\n",
                 "\n71 XBIAS vbn=vbn vdd=vin vss=vss bias_gen | 56.81u from vin, -56.81u from vss",
                 "\n73 MPASS d=vout g=gate s=vin b=vin pch w=50u l=200n m=16 | linear id=-396.1m ",
                 "\nVoltages: 0=0 vin=1.8 vout=812.4m ", " gate=144.3u");
}

TEST(AgentLevel, FormulasAndTheValuesOfTheLayoutOfAPdk) {
    const Written deck(kWithPdk, kPdk);
    Desk desk(deck.path);
    EXPECT_PARTS(desk.say("level", R"({"path": "xi0"})"),
                 "\nParameters: wp='2*wn'=800n (default)\n",
                 "\n6 xmn d=y g=a s=vss b=vss nch_mac l=30n w=wn=400n multi=1\n"
                 "7 xmp d=y g=a s=vdd b=vdd pch_mac l=30n w='wp*1.5'=1.2u multi=2\n"
                 "(Values of the layout, as ad and pd, are left out: circuit_text shows the lines "
                 "as they are written.)");
    EXPECT_PARTS(desk.say("level", R"({"path": "xi1"})"), "\nParameters: wp=3u, sa=2\n",
                 " w='wp*1.5'=4.5u multi=2\n");
}

// The level above a block finds what is wrong with its pins, and the block tells it, too
TEST(AgentLevel, TheChecksOfTheLineOfABlock) {
    const Written deck(
        ".subckt sw d s b\nm1 d g s b pch w=2u l=1u\nr1 g 0 1k\n.ends\n"
        ".subckt pair p s b\nx1 p s s sw\nx2 p s b sw\n.ends\n"
        "x3 out vdd vdd pair\nx4 out vdd 0 pair\nr1 out 0 10k\nv1 vdd 0 1\n.end\n");
    Desk desk(deck.path);
    EXPECT_TRUE(ends_with(desk.say("level", R"({"path": "x4"})"),
                          "\n8 x2 d=p s=s b=b sw\nOn the line of x4 itself, in the level above:\n"
                          "warning: The PMOS bulks in x4 are on 0. They are on its pin b. [x4, "
                          "deck.sp:11]"))
        << desk.say("level", R"({"path": "x4"})");
}

TEST(AgentLevel, WhatIsAlikeInALargeOneIsInOneRow) {
    const Written deck(
        ".subckt inv a y vdd vss\nmn y a vss vss nch w=1u l=100n\nmp y a vdd vdd pch w=2u "
        "l=100n\n.ends\nv1 n0 0 1\nxi1 n0 out vdd 0 inv\n" +
        many(1000,
             [](const string& k, const string& next) {
                 return "r" + k + " n" + k + " n" + next + (std::stoi(k) % 2 == 0 ? " 20" : " 10");
             }) +
        "d1 n5 0 dio area=3\n.end\n");
    Desk desk(deck.path);
    const string rows =
        "\nxi1 inv: in a=n0; out y=out; supply vdd=vdd vss=0\n"
        "r{i} resistor r=20 for i=0..998..2 (500 of them): 1=n{i} 2=n{i+1}\n"
        "r{i} resistor r=10 for i=1..999..2 (500 of them): 1=n{i} 2=n{i+1}\n"
        "v1 vsource dc=1: 1=n0 2=0\nd1 dio area=3: p=n5 n=0";
    EXPECT_PARTS(desk.say("level"), rows);
    EXPECT_PARTS(desk.say("overview"),
                 "\nThe top level has 1,003 elements. Those that are alike "
                 "are in one row, {i} is their number:" +
                     rows);
}

TEST(AgentLevel, ABlockWhoseLineAloneIsLongerThanAnAnswer) {
    string ports, nets;
    for (int k = 0; k < 3000; ++k) {
        ports += " bus" + std::to_string(k);
        nets += " net_bus" + std::to_string(k);
    }
    const Written deck(".subckt macro" + ports + "\nr1 bus0 bus1 1k\n.ends\nx1" + nets +
                       " macro\n.end\n");
    const string text = Desk(deck.path).say("level");
    EXPECT_PARTS(text, "\n5 x1 bus0=net_bus0 bus1=net_bus1 ");
    EXPECT_TRUE(ends_with(text, "\n… cut here: ask for a smaller part."));
    EXPECT_LT(text.size(), 30100u);
}

// ---- a part of a level

TEST(AgentLevel, SomeElementsAndNetsAsACircuitOfTheirOwn) {
    Desk desk(example(), example_listing());
    const string part =
        desk.say("level", R"({"path": "XLDO.XAMP", "only": ["MN1","MN2","MN0","pd_n"]})");
    EXPECT_TRUE(starts_with(
        part,
        "3 elements and 1 net of XLDO.XAMP (cell error_amp, ldo.sp:59).\nThese elements, "
        "with their lines, and behind | the operating point of ldo.lis:\n60 MN0 "))
        << part;
    EXPECT_PARTS(
        part, "\nNets only between them: tail\nNets to the rest of the circuit: ",
        "mirror (MP3, MP4, MPD2)", "out (a port of the cell, MP4, MPD)", "inp (a port of the cell)",
        "\nSupplies: vss\n", "\nThe nets that are asked for: pd_n (MPD2)\n",
        "\nTo match: Differential pair MN1, MN2 (the same size)\n", "\nVoltages: ", "tail=144.3u",
        "warning: MN0, the tail current of the differential pair MN1, MN2, is not in "
        "saturation");
    EXPECT_FALSE(contains(part, "MP3 :"));        // a mirror that is not in this part
    EXPECT_FALSE(contains(part, "MPD2 is open")); // and a check of a device that is not
    // nets alone; and the top level, which is no cell
    EXPECT_EQ(desk.say("level", R"({"path": "XLDO.XAMP", "only": ["tail"]})"),
              "1 net of XLDO.XAMP (cell error_amp, ldo.sp:59).\n"
              "The nets that are asked for: tail (MN0, MN1, MN2)\nVoltages: tail=144.3u");
    EXPECT_TRUE(starts_with(desk.say("level", R"({"only": ["XLDO"]})"),
                            "1 element of the top level.\nThese elements"));
    EXPECT_EQ(desk.refuse("level", R"({"path": "XLDO", "only": ["MPASS", "nix"]})"),
              "nix is no element and no net of XLDO. circuit_find tells where there is one.");
}

// As the window tells what a person has selected, with each message and when the agent asks
TEST(AgentLevel, WhatAPersonHasSelected) {
    Desk desk(example());
    spice::agent::Bench bench = desk.bench();
    string text;
    ASSERT_TRUE(spice::agent::selected_text(bench, "XLDO.XAMP", {{"MPD2"}, {}}, text));
    EXPECT_EQ(text,
              "Selected: XLDO.XAMP.MPD2, line 67: MPD2 d=mirror g=pd_n s=vdd b=vdd pch w=2u "
              "l=100n");
    ASSERT_TRUE(spice::agent::selected_text(bench, "XLDO.XAMP", {{}, {"out"}}, text));
    EXPECT_EQ(text, "Selected: the net XLDO.gate"); // (its full name, that of the highest level)
    ASSERT_TRUE(spice::agent::selected_text(bench, "XLDO.XAMP", {{}, {"tail", "vbn"}}, text));
    EXPECT_EQ(text,
              "Selected: 2 nets of this level:\nThe nets that are selected: tail (MN0, MN1, "
              "MN2); vbn (a port of the cell, MN0)");
    ASSERT_TRUE(spice::agent::part_text(bench, "XLDO.XAMP", {{"MN1", "MN2"}, {}}, 2, true, text));
    EXPECT_TRUE(starts_with(text,
                            "In XLDO.XAMP (cell error_amp, ldo.sp:59) the person has "
                            "selected 2 elements.\nThese elements, 2 to 2 of 2, with their "
                            "lines:\n62 MN2 "))
        << text;
    // of a large part a message has only the beginning
    const Written deck(many(300, [](const string& k, const string& next) {
        return "R" + k + " n" + k + " n" + next + " " + next;
    }));
    Desk large(deck.path);
    spice::agent::Bench part = large.bench();
    spice::agent::Selection selection;
    for (int k = 0; k < 250; ++k) selection.elements.push_back("R" + std::to_string(k));
    ASSERT_TRUE(spice::agent::selected_text(part, "", selection, text));
    EXPECT_TRUE(starts_with(text,
                            "Selected: 250 elements of this level. circuit_level with "
                            "selected: true has all of them, and their nets. The first 40:\n"
                            "2 R0 n0 n1 r=1\n"));
    EXPECT_EQ(lines_of(text).size(), 41u);
    ASSERT_TRUE(spice::agent::part_text(part, "", selection, 201, true, text));
    EXPECT_PARTS(text, "\nThese elements, 201 to 250 of 250, with their lines:\n202 R200 ",
                 "\nNets only between them: n0; n1; ",
                 "; and 190 more\nNets to the rest of the "
                 "circuit: n250 (R250)");
}

// ---------------------------------------------------------------------- find

TEST(AgentFind, NamesAndWhereACellIsUsed) {
    Desk desk(example());
    EXPECT_PARTS(desk.say("find", R"({"text": "inv"})"),
                 "inv is a cell (ldo.sp:12). It stands in 11 places of the netlist, 13 copies in "
                 "the circuit:\n",
                 "\nXDIV.XM.XQB, in cell latch, 2 copies");
    EXPECT_PARTS(desk.say("find", R"({"text": "mp"})"),
                 "14 found. Of a cell that is used often only one copy is listed:\n",
                 "\nXLDO.MPASS pmos pch, in cell ldo\n",
                 "\nXOSC.XI2.MP pmos pch, in cell inv, 13 copies\n");
    EXPECT_PARTS(desk.say("find", R"({"text": "XLDO.*gate*"})"), "\nXLDO.gate net, in cell ldo");
    EXPECT_TRUE(
        starts_with(desk.say("find", R"({"text": "nix"})"), "Nothing has a name like nix."));
    Desk drawn(virtuoso());
    EXPECT_PARTS(drawn.say("find", R"({"text": "/I0/M7"})"), "xi0.mm7 ");
}

TEST(AgentFind, ACellThatTheNetlistDoesNotHave) {
    const Written deck(
        ".subckt a x y\nx1 x y lost w=1u\n.ends\nx1 1 0 a\nx2 1 0 a\nx3 1 0 LOST\n"
        "v1 1 0 1\n.end\n");
    EXPECT_PARTS(Desk(deck.path).say("find", R"({"text": "lost"})"),
                 "The netlist does not have the cell lost. 2 lines call it:\n",
                 "\nx3, at the top level (deck.sp:7)", "\nx1.x1, in cell a (deck.sp:3), 2 copies");
}

// ---------------------------------------------------------------------- text

TEST(AgentText, TheLinesOfACellAndThoseAroundADevice) {
    Desk desk(example());
    EXPECT_EQ(desk.say("text", R"({"path": "nand2"})"),
              "ldo.sp:17 to 22\n"
              "    17\t.subckt nand2 a b y vdd vss\n"
              "    18\tMNA y a mid vss nch w=2u l=0.1u\n"
              "    19\tMNB mid b vss vss nch w=2u l=0.1u\n"
              "    20\tMPA y a vdd vdd pch w=2u l=0.1u\n"
              "    21\tMPB y b vdd vss pch w=2u l=0.1u\n"
              "    22\t.ends nand2");
    const string device = desk.say("text", R"({"path": "XLDO.XAMP.MPD2"})");
    EXPECT_TRUE(starts_with(device, "ldo.sp:64 to 71\n")) << device;
    EXPECT_PARTS(device, "\n    67\tMPD2 mirror pd_n vdd vdd pch w=2u l=0.1u\n");
    desk.level = "XLDO.XAMP";
    EXPECT_PARTS(desk.say("text"), "\n    59\t.subckt error_amp ");
    EXPECT_EQ(desk.refuse("text", R"({"path": "XLDO.gate"})"),
              "XLDO.gate is a net. circuit_net tells what is on it.");
    EXPECT_EQ(desk.refuse("text", R"({"path": "nand2", "first": 7})"), "It has only 6 lines.");
}

TEST(AgentText, LongFilesAndLongLines) {
    const Written deck(
        ".subckt load a\n" +
        many(1500, [](const string& k, const string&) { return "r" + k + " a n" + k + " 1k\r"; }) +
        ".ends\nx1 b load\nv1 b 0 pwl(" +
        replaced(many(3000, [](const string& k, const string&) { return k + "n 1"; }), "\n", " ") +
        ")\n.end\n");
    Desk desk(deck.path);
    EXPECT_TRUE(starts_with(desk.say("text", R"({"path": "x1"})"),
                            // (without the other half of the end of a line)
                            "deck.sp:2 to 401 of 1503 (go on with first: 401)\n"
                            "     2\t.subckt load a\n     3\tr0 a n0 1k\n     4\tr1 a n1 1k\n"));
    EXPECT_TRUE(starts_with(desk.say("text", R"({"path": "x1", "first": 1501})"),
                            "deck.sp:1502 to 1503\n"));
    const string wave = desk.say("text", R"({"path": "v1"})");
    EXPECT_PARTS(wave, "v1 b 0 pwl(0n 1 1n 1 ", " letters)\n");
    EXPECT_LT(wave.size(), 3000u);
}

// (the lines around it, not the cell of the PDK that it is)
TEST(AgentText, ADeviceOfAPdk) {
    const Written deck(kWithPdk, kPdk);
    const string text = Desk(deck.path).say("text", R"({"path": "xi0.xmp"})");
    EXPECT_TRUE(starts_with(text, "deck.sp:4 to 11\n")) << text;
    EXPECT_PARTS(text, "w='wp*1.5' multi=2 ad=36e-15 ");
}
