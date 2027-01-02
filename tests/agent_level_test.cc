// The tools that tell what is there: circuit_overview, circuit_level, circuit_find and
// circuit_text.
#include <gtest/gtest.h>

#include <set>
#include <string>

#include "agent/part.h"
#include "agent_kit.h"

using namespace agent_kit;
using std::string;

namespace {

// The devices of a PDK are cells, with values of the layout on each line
const string kLayout = " ad=36e-15 as=36e-15 pd=980e-9 ps=980e-9 nrd=0.1 nrs=0.1 sa=90e-9 sb=90e-9";
string pdk_cell(const string& x) {
    return ".subckt " + x +
           "ch_mac d g s b l=30n w=100n multi=1 ad=0 as=0 pd=0 ps=0 nrd=0 nrs=0 "
           "sa=0 sb=0\nm1 d g s b " +
           x + "ch l=l w=w\n.ends\n.model " + x + "ch " + x + "mos level=1\n";
}
const Files kPdk = {{"pdk.lib", "* pdk\n.lib tt\n" + pdk_cell("n") + pdk_cell("p") + ".endl tt\n"}};
const string kWithPdk = ".lib 'pdk.lib' tt\n.option post scale=1\n.param wn=400n\n"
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

TEST(AgentOverview, AsManyAsTheNetlistHas) {
    const auto lines = [](const string& start, const string& end) {
        return many(300, [&](const string& k, const string&) { return start + k + end; });
    };
    const Written deck("v1 a 0 1\n" + lines(".param p", "=1") + lines(".option o", "=1") +
                       ".tran 1n 10n\n" + lines(".meas tran m", " avg v(a)") + ".end\n");
    const spice::agent::Value all = json_of(Desk(deck.path).netlist().navigator().simulation());
    for (const char* list : {"params", "options", "measures"}) {
        EXPECT_EQ(all[list].elements().size(), 300u) << list;
    }
}

// Each analysis with the numbers that its line does not show itself
TEST(AgentOverview, WhatTheAnalysesRunMeasureAndWrite) {
    const Written deck(
        ".param vdd=0.9 tper=10n ts='tper/2000' te='8*tper+5n' name=str('a b')\n"
        "v1 vdd 0 vdd\nvin in 0 pulse(0 vdd 0 10p 10p 'tper/2' tper)\nr1 in out 1k\n"
        ".tran ts te\n"
        ".tran 1p 10n 10p 100n start=5n\n"
        ".tran 1p 10n sweep data=corner\n"
        ".tran 1p 10n sweep monte=30\n"
        ".dc vdd 0.6 'vdd+0.1' 0.1 sweep temp lin 3 -40 125\n"
        ".ac dec 10 1 1g\n"
        ".op 10n 'tper*2'\n"
        ".data corner vdd tper\n0.8 1n\n0.9 2n\n.enddata\n"
        ".probe tran v(out) i(v1) v(nowhere)\n"
        ".meas tran td trig v(in) val='vdd/2' rise=last targ v(out) val='vdd/2' rise=1\n"
        ".meas tran late param='td*2'\n.end\n");
    EXPECT_PARTS(Desk(deck.path).say("overview"),
                 "\nWhat is simulated:\n"
                 ".tran ts te (deck.sp:6): steps of 5ps up to 85ns\n"
                 ".tran 1p 10n 10p 100n start=5n (deck.sp:7)\n"
                 ".tran 1p 10n sweep data=corner (deck.sp:8): vdd tper = 800m 1n; 900m 2n\n"
                 ".tran 1p 10n sweep monte=30 (deck.sp:9)\n"
                 ".dc vdd 0.6 'vdd+0.1' 0.1 sweep temp lin 3 -40 125 (deck.sp:10): "
                 "vdd from 600m to 1 in 5 points\n"
                 ".ac dec 10 1 1g (deck.sp:11)\n"
                 ".op 10n 'tper*2' (deck.sp:12): at 20ns\n"
                 ".meas tran td trig v(in) val='vdd/2' rise=last targ v(out) val='vdd/2' rise=1 "
                 "(deck.sp:18): trig val=450m, targ val=450m\n"
                 ".meas tran late param='td*2' (deck.sp:19)\n"
                 ".probe tran v(out) i(v1) (deck.sp:17)\n"
                 "(.probe tran v(out) i(v1) v(nowhere): the circuit has no node nowhere: ",
                 "\nParameters: vdd=0.9, tper=10n, ts='tper/2000'=5p, te='8*tper+5n'=85n, name=");
}

TEST(AgentOverview, ManyRowsOfDataAndManyLines) {
    const Written deck(
        "r1 a 0 r=x\nv1 a 0 1\n.param x=1\n.dc data=long\n.data long x\n" +
        many(40, [](const string& k, const string&) { return k + "k"; }) + ".enddata\n" +
        many(70, [](const string& k, const string&) { return ".meas dc m" + k + " max v(a)"; }) +
        many(15, [](const string&, const string&) { return string(".print dc v(a)"); }) + ".end\n");
    EXPECT_PARTS(Desk(deck.path).say("overview"),
                 "\n.dc data=long (deck.sp:5): x from 0 to 39k in 40 points\n.meas dc m0 max v(a) ",
                 "\n.meas dc m58 max v(a) (deck.sp:106)\n… and 11 more\n.print dc v(a) ",
                 "\n… and 3 more lines that write results\nTemperature: ");
    // (when there is nothing but them, too)
    const Written measures("r1 a 0 1k\nv1 a 0 1\n" + many(61, [](const string& k, const string&) {
                               return ".meas tran m" + k + " max v(a)";
                           }));
    EXPECT_PARTS(Desk(measures.path).say("overview"),
                 "\n.meas tran m59 max v(a) (deck.sp:63)\n… and 1 more\n");
}

TEST(AgentOverview, TheWiresOfAnExtraction) {
    EXPECT_PARTS(Desk(repo("tests/decks/dspf_hier/post.sp")).say("overview"),
                 "\nIt includes 1 file: top.dspf\n",
                 "\nWires of an extraction, for the cell top: top.dspf has 5 nets with 12 "
                 "resistors and 5 capacitors\n");
    TempFolder folder;
    folder.write("a.dspf", "*|DSPF 1.5\n*|DIVIDER /\n.SUBCKT top a b\n*|NET a 1e-15\nR1 a a:1 10\n"
                           "*|NET gone 1e-15\nC1 gone 0 1e-15\n.ENDS\n");
    folder.write("deck.sp",
                 "* t\n.option sim_dspf=\"top a.dspf\"\n.subckt top a b\nr1 a b 1k\n.ends\n"
                 "x1 1 0 top\nv1 1 0 1\n.op\n.end\n");
    EXPECT_PARTS(
        Desk(folder.file("deck.sp")).say("overview"),
        "\nWires of an extraction, for the cell top: a.dspf has 2 nets with 1 resistor and "
        "1 capacitor; 1 of these nets is not in the netlist\n");
}

TEST(AgentOverview, AFileThatOnlyDefinesCells) {
    Desk desk(repo("tests/decks/async_sync_dff.cdl"));
    EXPECT_PARTS(desk.say("overview"),
                 "\nThe file only defines cells. Its top cells, the largest first:\n");
    // empty cells, as a layout leaves them, are only counted
    const string cell = "\nm1 a b c d nch\n.ends\n";
    const Written layout(".subckt via a b\n.ends\n.subckt one a b c d" + cell +
                         ".subckt two a b c d\nm2 a b c d nch\nx1 a b c d one" + cell);
    EXPECT_PARTS(Desk(layout.path).say("overview"),
                 "Its top cells, the largest first:\ntwo (3 transistors)\n… and 1 more without a "
                 "transistor (circuit_level with path \"\")\n",
                 "\nCells, by size:\ntwo: 3 transistors, a top cell\none: 1 transistor, used 1 "
                 "time, first at two.x1\nvia: 0 transistors, a top cell\n");
    // a library of cells that do not use each other
    const Written library(".subckt one a b c d" + cell + ".subckt two a b c d" + cell);
    EXPECT_PARTS(Desk(library.path).say("overview"),
                 "\nThe file only defines cells, and none of them uses another one.\n\nCells, by "
                 "size:\none: 1 transistor, a top cell\n");
    // one that is a device of a PDK is no cell of the list, and the others do use each other
    const Written wrapper(
        ".subckt nch_mac d g s b w=1u l=100n\nm0 d g s b nch w=w l=l\n.ends\n"
        ".subckt inv a y\nm1 y a 0 0 nch w=1u l=1u\nm2 y a vdd vdd pch w=1u l=1u\n.ends\n"
        ".subckt top a y\nx1 a n inv\nx2 n y inv\n.ends\n");
    EXPECT_PARTS(Desk(wrapper.path).say("overview"), " transistors, 2 cells. ",
                 "Its top cells, the largest first:\ntop (4 transistors)\nnch_mac (1 transistor)\n",
                 "\nCells, by size:\ntop: 4 transistors, a top cell\ninv: 2 transistors, used ");
}

TEST(AgentOverview, ManyCellsInParts) {
    const Written deck(many(300, [](const string& k, const string&) {
        return ".subckt c" + k + " a\nr1 a 0 1\n.ends";
    }));
    Desk desk(deck.path);
    EXPECT_PARTS(desk.say("overview"), "\nCells, by size, 1 to 60 of 300:\nc0: ",
                 "\n… and 240 more (circuit_overview with first: 61)\n");
    const string rest = desk.say("overview", R"({"first": 61})");
    EXPECT_TRUE(starts_with(rest, "Cells, by size, 61 to 260 of 300:\nc60: ")) << rest;
    EXPECT_PARTS(rest, "\n… and 40 more (circuit_overview with first: 261)");
    EXPECT_EQ(lines_of(desk.say("overview", R"({"first": 261})")).size(), 41u);
    EXPECT_EQ(desk.refuse("overview", R"({"first": 301})"), "The list has only 300 entries.");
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

// An M line can have its length and width without their names. `.option wl`: the width comes first
TEST(AgentLevel, SizesWithoutNames) {
    const string line = "m1 d g 0 0 nch 2u 10u ad=1p\n";
    for (const bool is_width_first : {false, true}) {
        const Written deck(line + (is_width_first ? ".option wl\n" : ""));
        Desk desk(deck.path);
        const string size = is_width_first ? "l=10u w=2u" : "l=2u w=10u";
        EXPECT_PARTS(desk.say("level"), "\n2 m1 d=d g=g s=0 b=0 nch " + size + "\n");
        EXPECT_PARTS(desk.say("devices", R"({"where": "w>5u"})"),
                     is_width_first ? " 0 fit w>5u." : " 1 fits w>5u.");
    }
}

// The one closest to the top wins, also over the value on the line (`parhier=global`)
TEST(AgentLevel, AParameterThatALevelAboveHasToo) {
    const Written deck(".subckt inv a y wn=1u\nm1 y a 0 0 nch w=wn l=100n\n.ends\n"
                       ".subckt buf a y wn=2u\nx1 a n inv wn=4u\nx2 n y inv\n.ends\n"
                       "xb in out buf\nv1 in 0 1\n.model nch nmos\n.end\n");
    Desk desk(deck.path);
    EXPECT_PARTS(desk.say("level", R"({"path": "xb.x1"})"), "\nParameters: wn=2u (written as 4u)\n",
                 " nch w=2u l=100n");
    EXPECT_PARTS(desk.say("level", R"({"path": "xb.x2"})"),
                 "\nParameters: wn=2u (written as 1u) (default)\n");
    EXPECT_PARTS(desk.say("level", R"({"path": "xb"})"), "\nParameters: wn=2u (default)\n",
                 " x1 a=a y=n inv wn=2u (written as 4u)\n");
}

// The level above a block finds what is wrong with its pins, and the block tells it, too
TEST(AgentLevel, TheChecksOfTheLineOfABlock) {
    const Written deck(".subckt sw d s b\nm1 d g s b pch w=2u l=1u\nr1 g 0 1k\n.ends\n"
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
    const string rows = "\nxi1 inv: in a=n0; out y=out; supply vdd=vdd vss=0\n"
                        "r{i} resistor r=20 for i=0..998..2 (500 of them): 1=n{i} 2=n{i+1}\n"
                        "r{i} resistor r=10 for i=1..999..2 (500 of them): 1=n{i} 2=n{i+1}\n"
                        "v1 vsource dc=1: 1=n0 2=0\nd1 dio area=3: p=n5 n=0";
    EXPECT_PARTS(desk.say("level"), rows);
    EXPECT_PARTS(desk.say("overview"), "\nThe top level has 1,003 elements. Those that are alike "
                                       "are in one row, {i} is their number:" +
                                           rows);
}

// Of a level between a few elements and many: rows only when most of it is alike, and when there is
// no operating point, which a row does not tell
TEST(AgentLevel, WhatIsAlikeInAMediumOneIsInOneRow) {
    const Files listing = {
        {"deck.lis", " ****** operating point information tnom=  25.000 temp=  25.000 ******\n"
                     " + 0:bl0 = 900.0000m 0:wl = 500.0000m\n\n **** mosfets\n\n subckt\n"
                     " element   0:mn0\n region   Saturati\n  id        10.0000u\n\n"}};
    const auto array = [](int count) {
        string text;
        for (int k = 0; k < count; ++k) {
            const string number = std::to_string(k);
            text += "mn" + number + " bl" + number + " wl 0 0 nch w=1u l=0.1u\n";
        }
        return text + ".model nch nmos\n.end\n";
    };
    const Written few(array(40)), deck(array(41), listing);
    EXPECT_PARTS(Desk(few.path).say("level"), "\nElements, with their lines:\n2 mn0 d=bl0 ",
                 "\n41 mn39 d=bl39 ");
    EXPECT_PARTS(Desk(deck.path).say("level"),
                 "\nIt has 41 elements: 41 nch.\nThose that are alike are in one row, {i} is "
                 "their number:\nmn{i} nch w=1u l=100n for i=0..40 (41 of them): d=bl{i} g=wl "
                 "s=0 b=0\n");
    Desk with_point(deck.path, deck.folder.file("deck.lis"));
    EXPECT_PARTS(with_point.say("level"), "\n2 mn0 d=bl0 ", " id=10u", "\n42 mn40 d=bl40 ");

    string chain;
    for (int k = 0; k < 60; ++k) {
        chain += "r" + word(k) + " " + word(k) + " " + word(k + 1) + " 1k\n";
    }
    EXPECT_PARTS(Desk(Written(chain + ".end\n").path).say("level"), "\n2 ra a b r=1k\n",
                 "\n61 rbh bh bi r=1k\n");
}

TEST(AgentLevel, ABlockWhoseLineAloneIsLongerThanAnAnswer) {
    string ports, nets;
    for (int k = 0; k < 3000; ++k) {
        ports += " p" + word(k);
        nets += " net_" + word(k);
    }
    const Written deck(".subckt macro" + ports + "\nr1 pa pb 1k\n.ends\nx1" + nets +
                       " macro\n.end\n");
    const string text = Desk(deck.path).say("level");
    EXPECT_PARTS(text, "\n5 x1 pa=net_a pb=net_b ");
    EXPECT_TRUE(ends_with(text, "\n… cut here: ask for a smaller part."));
    EXPECT_LT(text.size(), 30100u);
}

// Each bus of a block with more than a few pins is one word, its pins and their nets one by one
TEST(AgentLevel, TheBusesOfABlockWithManyPins) {
    const auto bus = [](const string& name, int from, int to) {
        string all;
        for (int k = from;; k += from < to ? 1 : -1) {
            all += " " + name + "<" + std::to_string(k) + ">";
            if (k == to) return all;
        }
    };
    string cell = ".subckt reg vdd vss en" + bus("d", 19, 0) + bus("q", 19, 0) + "\nr0 en vss 1k\n";
    for (int k = 0; k < 20; ++k) {
        const string n = std::to_string(k), pins = " q<" + n + "> d<" + n + "> ";
        cell +=
            "mn" + n + pins + "vss vss nch w=1u l=1u\nmp" + n + pins + "vdd vdd pch w=2u l=1u\n";
    }
    const Written deck(cell + ".ends\n.subckt top" + bus("in", 0, 19) + " on vdd\nx1 vdd 0 on" +
                       bus("in", 0, 19) + bus("a", 19, 0) + " reg\nx2 vdd 0 on" + bus("a", 19, 0) +
                       " b<7> b<6>" + bus("c", 2, 19) + " reg\n.ends\n");
    Desk desk(deck.path);
    EXPECT_PARTS(
        desk.say("level", R"({"path": "top"})"),
        "\n22 ports in their order, a bus in the place of its first: in<{0..19}> (in), on, "
        "vdd (supply)\n",
        " x1 vdd=vdd vss=0 en=on d<{19..0}>=in<{0..19}> q<{19..0}>=a<{19..0}> reg\n",
        " x2 vdd=vdd vss=0 en=on d<{19..0}>=a<{19..0}> q<19>=b<7> q<18>=b<6> "
        "q<{17..0}>=c<{2..19}> reg\n");
    EXPECT_PARTS(desk.say("level", R"({"path": "top.x1"})"),
                 ": vdd (supply), vss = 0 (supply), en = top.on, d<{19..0}> = top.in<{0..19}> "
                 "(in), q<{19..0}> = top.a<{19..0}> (out)\n");
    EXPECT_PARTS(desk.say("level", R"({"path": "top", "only": ["x2"]})"),
                 "\nNets only between them: b<7>; b<6>; c<{2..19}>\n"
                 "Nets to the rest of the circuit: on (a port of the cell, x1); a<{19..0}> (x1)\n");
}

// The nets on the ports have their full names, those of all levels none of a top cell
TEST(AgentLevel, TheNetsOnThePortsOfABlock) {
    const string cells = "*.GLOBAL vdd!\n"
                         ".subckt inv a y vdd vss\nm1 y a vss vss nch w=1u l=1u\n"
                         "m2 y a vdd vdd pch w=1u l=1u\n.ends\n"
                         ".subckt buf a y vss\nx1 a n vdd! vss inv\nx2 n y vdd! 0 inv\n.ends\n"
                         ".subckt top in out\nx3 in out 0 buf\n.ends\n";
    Desk desk(Written(cells).path);
    EXPECT_PARTS(
        desk.say("level", R"({"path": "top.x3.x1"})"),
        "\nPorts in their order: a = top.in (in), y = top.x3.n (out), vdd = vdd! (supply), "
        "vss = 0 (supply)\n");
    Desk whole(Written(cells + "xt din dout top\nv1 din 0 1\nv2 vdd! 0 1\n").path);
    EXPECT_PARTS(whole.say("level", R"({"path": "xt.x3.x1"})"),
                 "\nPorts in their order: a = din (in), y = xt.x3.n (out), ",
                 " vss = 0 (supply)\n");
}

// ---- a part of a level

TEST(AgentLevel, SomeElementsAndNetsAsACircuitOfTheirOwn) {
    Desk desk(example(), example_listing());
    const string part =
        desk.say("level", R"({"path": "XLDO.XAMP", "only": ["MN1","MN2","MN0","pd_n"]})");
    EXPECT_TRUE(starts_with(
        part, "3 elements and 1 net of XLDO.XAMP (cell error_amp, ldo.sp:59).\nThese elements, "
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
    EXPECT_EQ(text, "Selected: XLDO.XAMP.MPD2, line 67: MPD2 d=mirror g=pd_n s=vdd b=vdd pch w=2u "
                    "l=100n");
    ASSERT_TRUE(spice::agent::selected_text(bench, "XLDO.XAMP", {{}, {"out"}}, text));
    EXPECT_EQ(text, "Selected: the net XLDO.gate"); // (its full name, that of the highest level)
    ASSERT_TRUE(spice::agent::selected_text(bench, "XLDO.XAMP", {{}, {"tail", "vbn"}}, text));
    EXPECT_EQ(text, "Selected: 2 nets of this level:\nThe nets that are selected: tail (MN0, MN1, "
                    "MN2); vbn (a port of the cell, MN0)");
    ASSERT_TRUE(spice::agent::part_text(bench, "XLDO.XAMP", {{"MN1", "MN2"}, {}}, 2, true, text));
    EXPECT_TRUE(starts_with(text, "In XLDO.XAMP (cell error_amp, ldo.sp:59) the person has "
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
    EXPECT_TRUE(starts_with(text, "Selected: 250 elements of this level. circuit_level with "
                                  "selected: true has all of them, and their nets. The first 40:\n"
                                  "2 R0 n0 n1 r=1\n"));
    EXPECT_EQ(lines_of(text).size(), 41u);
    ASSERT_TRUE(spice::agent::part_text(part, "", selection, 201, true, text));
    EXPECT_PARTS(text, "\nThese elements, 201 to 250 of 250, with their lines:\n202 R200 ",
                 "\nNets only between them: n{0..249}\n"
                 "Nets to the rest of the circuit: n250 (R250)\n");
}

TEST(AgentLevel, BlocksWithoutTheirCell) {
    Desk desk(repo("tests/decks/errors.sp"));
    EXPECT_PARTS(desk.say("level"), "\n28 X2 a cell (the cell has other pins)\n",
                 "\n30 X4 a b nowhere (the netlist does not have it)\n");
    EXPECT_PARTS(desk.say("level", R"({"path": "X6"})"),
                 "\n17 X1 a b loop (the cell is inside itself)\n");
    // each of them is one check
    const string checks = desk.say("checks");
    EXPECT_PARTS(checks, "\nerror: The cell loop is inside itself. X1 uses it. A simulator refuses",
                 "\nerror: The cell nowhere is missing. X4 uses it. The netlist does not define it",
                 "\nerror: X2 has 1 pin, its cell has 2. ");
    EXPECT_EQ(checks.find("errors.sp:17]"), checks.rfind("errors.sp:17]")) << checks;
}

// ---------------------------------------------------------------------- find

TEST(AgentFind, NamesAndWhereACellIsUsed) {
    Desk desk(example());
    EXPECT_PARTS(desk.say("find", R"({"text": "inv"})"),
                 "inv is a cell (ldo.sp:12), with 13 copies in the circuit. It stands in 11 places "
                 "of the netlist:\n",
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

TEST(AgentFind, LongListsInParts) {
    const Written deck(
        ".subckt cell a\nr1 a 0 1\n.ends\n" +
        many(250, [](const string& k, const string&) { return "x" + k + " n cell"; }) + ".end\n");
    Desk desk(deck.path);
    const string uses = desk.say("find", R"({"text": "cell"})");
    EXPECT_PARTS(uses, "It stands in 250 places of the netlist, 1 to 100 of 250:\nx0, at the top ",
                 "\n… and 150 more (go on with first: 101)");
    EXPECT_PARTS(desk.say("find", R"({"text": "cell", "first": 201})"),
                 "It stands in 250 places of the netlist, 201 to 250 of 250:\nx200, at the top ",
                 "\nx249, at the top level");
    EXPECT_PARTS(desk.say("find", R"({"text": "x*", "first": 101})"),
                 "250 found, 101 to 200 of 250. ", "\n… and 50 more (go on with first: 201)");
    for (const char* text : {"cell", "x*"}) {
        EXPECT_EQ(desk.refuse("find", string(R"({"text": ")") + text + R"(", "first": 251})"),
                  "The list has only 250 entries.");
    }
}

// What fits best is first, and each name is there once, however many stand before it in the netlist
TEST(AgentFind, TheBestOfManyNames) {
    const Written deck(
        ".subckt c1 q\n" +
        many(600,
             [](const string& k, const string&) { return "rzab" + k + " xab" + k + " q 1k"; }) +
        ".ends\n.subckt c2 q\n" +
        many(30, [](const string& k, const string&) { return "r" + k + " abq" + k + " q 1k"; }) +
        ".ends\nx1 a c1\nx2 a c2\nv1 a 0 1\n");
    Desk desk(deck.path);
    size_t rows = 0;
    std::set<string> names;
    for (int first = 1; first <= 1230; first += 100) {
        const Texts lines =
            lines_of(desk.say("find", R"({"text": "ab", "first": )" + std::to_string(first) + "}"));
        for (size_t k = 1; k < lines.size(); ++k) { // (behind the head)
            if (starts_with(lines[k], "…")) continue;
            names.insert(lines[k]);
            ++rows;
            EXPECT_TRUE(rows > 30 || starts_with(lines[k], "x2.abq")) << lines[k];
        }
    }
    EXPECT_EQ(rows, 1230u);
    EXPECT_EQ(names.size(), 1230u);
}

TEST(AgentFind, ACellThatTheNetlistDoesNotHave) {
    const Written deck(".subckt a x y\nx1 x y lost w=1u\n.ends\nx1 1 0 a\nx2 1 0 a\nx3 1 0 LOST\n"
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
