// The tools that look at devices: circuit_devices, circuit_values and circuit_checks.
#include <gtest/gtest.h>

#include <string>

#include "agent_kit.h"

using namespace agent_kit;
using std::string;

namespace {

// The devices that a filter finds, in the level `path` if that is not empty
string where(const string& filter, const string& path = "") {
    return R"({"where":")" + filter + (path.empty() ? "" : R"(","path":")" + path) + "\"}";
}
string at(const string& path) { return R"({"path":")" + path + "\"}"; }
string of_kind(const string& kind) { return R"({"kind":")" + kind + "\"}"; }

// The devices in an answer: a line of one begins with the number of its line, `  66 MPD d=out`
size_t devices_in(const string& text) {
    size_t count = 0;
    for (const string& line : lines_of(text)) {
        const size_t end = line.find_first_not_of("0123456789", 2);
        count += starts_with(line, "  ") && end != string::npos && end > 2 && line[end] == ' ';
    }
    return count;
}

} // namespace

// ------------------------------------------------------------- circuit_devices

TEST(AgentDevices, ByModelSizeAndNet) {
    Desk desk(example());
    EXPECT_EQ(desk.say("devices", where("pch l<150n net=out")),
              "34 devices (60 in the circuit) in the top level and all below. 1 (1 in the "
              "circuit) fits pch l<150n net=out. Those of a cell that is used often are listed "
              "once.\n"
              "(The top level has no net out: each cell was asked for its own net with this "
              "name.)\n"
              "XLDO.XAMP (cell error_amp):\n"
              "  66 MPD d=out g=pdb s=vdd b=vdd pch w=2u l=100n");
    // (words between the conditions change nothing)
    EXPECT_EQ(replaced(desk.say("devices", where("pch and l < 150n, net=out")),
                       "pch and l < 150n, net=out", "pch l<150n net=out"),
              desk.say("devices", where("pch l<150n net=out")));
    // A net of the level is followed into the blocks
    EXPECT_EQ(desk.say("devices", where("g=gate", "XLDO")),
              "18 devices in XLDO and all below. 1 fits g=gate.\n"
              "(On the net XLDO.gate, followed through the pins of the blocks into all levels.)\n"
              "XLDO (cell ldo):\n"
              "  73 MPASS d=vout g=gate s=vin b=vin pch w=50u l=200n m=16");
    EXPECT_EQ(devices_in(desk.say("devices", where("net=gate", "XLDO"))), 4u);
    EXPECT_EQ(desk.say("devices", where("w>1m")),
              "34 devices (60 in the circuit) in the top level and all below. 0 fit w>1m.");
    EXPECT_EQ(desk.say("devices", at("inv")), "2 devices in XOSC.XI2 and all below.\n"
                                              "XOSC.XI2 (cell inv):\n"
                                              "  13 MN d=y g=a s=vss b=vss nch w=1u l=100n\n"
                                              "  14 MP d=y g=a s=vdd b=vdd pch w=2u l=100n");
}

TEST(AgentDevices, ByTheOperatingPointOfEachCopy) {
    Desk desk(example(), example_listing());
    const string text = desk.say("devices", where("region=linear", "XLDO.XAMP"));
    EXPECT_PARTS(text, "9 devices in XLDO.XAMP and all below. 4 fit region=linear.\n",
                 "\n  60 MN0 d=tail g=vbn s=vss b=vss nch w=4u l=500n m=2 | linear id=148.8n ",
                 "\nXLDO.XAMP.XPDB (cell inv):\n  14 MP ");
    // two copies of a cell, and one device is in saturation in each: not the same one
    EXPECT_PARTS(desk.say("devices", where("cell=latch region=saturation")),
                 " 2 in the circuit fit cell=latch region=saturation. Each copy of a cell was "
                 "looked at with its own operating point.\n",
                 "\nXDIV.XM (cell latch):\n  29 MNK ", "\nXDIV.XS (cell latch):\n  26 MPS ");
    // also with a path, which each copy has for itself
    EXPECT_PARTS(desk.say("devices", where("sat path=XDIV.*")), " 2 in the circuit fit ",
                 "\nXDIV.XM (cell latch):\n  29 MNK ", "\nXDIV.XS (cell latch):\n  26 MPS ");
    EXPECT_PARTS(desk.say("devices", where("sat path!=*.XM")), " 6 in the circuit fit ");
    // (`linreg` is a part of a name, and `linear` does not begin so)
    EXPECT_PARTS(desk.say("devices", where("linreg")), " all below. 0 fit linreg.");
    Desk quiet(example());
    EXPECT_PARTS(quiet.refuse("devices", where("region=linear")),
                 "region needs the operating point of a simulation");
}

// Two of the five inverters are on `vdd!`, and two are in `x2`: the copies of a cell are not alike
TEST(AgentDevices, NotOnANetAndByThePathOfACopy) {
    const Written deck(
        ".global vdd!\n"
        ".subckt inv a y vdd\nmp y a vdd vdd pch w=2u l=100n\nmn y a 0 0 nch w=1u l=100n\n.ends\n"
        ".subckt pair a b y\nx1 a n vdd! inv\nx2 b y vreg inv\n.ends\n"
        "x1 in n1 out pair\nx2 in n2 out2 pair\nx3 n1 n2 vio inv\nv1 vdd! 0 1\nv2 in 0 1\n");
    Desk desk(deck.path);
    EXPECT_PARTS(desk.say("devices", where("mp b=vdd!")), ". 1 (2 in the circuit) fits ",
                 "\n(On the net vdd!, followed through the pins of the blocks into all levels.)\n"
                 "x1.x1 (cell inv, 2 copies):\n  4 mp ");
    EXPECT_PARTS(desk.say("devices", where("mp b!=vdd!")), ". 1 (3 in the circuit) fits ",
                 "\n(Not on the net vdd!, followed through the pins of the blocks into all "
                 "levels.)\nx3 (cell inv, 3 copies):\n  4 mp ");
    // (only what has a bulk: no source)
    EXPECT_PARTS(desk.say("devices", where("b!=vdd!")), ". 3 (8 in the circuit) fit b!=vdd!.");
    EXPECT_PARTS(desk.say("devices", where("vsource b!=vdd!")), ". 0 fit ");
    EXPECT_PARTS(desk.say("devices", where("mp net=n1")), ". 1 (2 in the circuit) fits ");
    EXPECT_PARTS(desk.say("devices", where("mp net=n1 d!=n2 d!=out2")),
                 ". 1 (1 in the circuit) fits ",
                 "\n(On the net n1 and on none of the nets n2 and out2, followed through ",
                 "\nx1.x2 (cell inv):\n  4 mp ");
    EXPECT_PARTS(desk.say("devices", where("mn path=x2*")), ". 1 (2 in the circuit) fits ",
                 "\nx2.x1 (cell inv, 2 copies):\n  5 mn ");
    EXPECT_PARTS(desk.say("devices", where("mn path!=x*.x1")), ". 1 (3 in the circuit) fits ",
                 "\nx3 (cell inv, 3 copies):\n  5 mn ");
    // where nothing can be followed, each cell is asked
    EXPECT_PARTS(desk.say("devices", where("mp b!=vreg")), ". 1 (5 in the circuit) fits ",
                 "\n(The top level has no net vreg: each cell was asked for its own net with this "
                 "name.)\n");
    EXPECT_PARTS(desk.say("devices", where("mp b=vd*")), ". 1 (5 in the circuit) fits ",
                 "\n(Each cell was asked for its own nets with names like vd*: a net of a level "
                 "above has the name of the pin there.)\n");
}

// On a net is what has a pin on it, however small its cell is, and also what has both ends there. A
// source of 0 V is a device between two nets
TEST(AgentDevices, OnTheNetsOfSmallCellsAndOfASourceOfZeroVolts) {
    const Written deck(
        ".subckt blk in out vss\nm1 out in vss vss nch w=1u l=100n\nrdummy vss vss 100\n.ends\n"
        ".subckt rcf in out\nr1 in mid 1k\nr2 mid out 1k\nc1 mid 0 1p\n.ends\n"
        "x1 a b vss blk\nxf vin a rcf\nv1 vin 0 1\nv2 vss 0 0\nr9 b 0 1k\n");
    Desk desk(deck.path);
    EXPECT_PARTS(desk.say("devices", where("net=a")), ". 2 fit net=a.\n",
                 "\nx1 (cell blk):\n  3 m1 ", "\nxf (cell rcf):\n  8 r2 mid out r=1k");
    EXPECT_PARTS(desk.say("devices", where("net=vss")), ". 3 fit net=vss.\n(On the net vss, ",
                 "\nthe top level:\n  14 v2 vss 0 dc=0\n",
                 "\nx1 (cell blk):\n  4 rdummy vss vss r=100\n  3 m1 ");
    EXPECT_PARTS(desk.say("devices", where("resistor net!=vss")), ". 3 fit ");
    // (on the ground in a cell without a port for it)
    EXPECT_PARTS(desk.say("devices", where("net=0")), ". 4 fit net=0.\n",
                 "\nxf (cell rcf):\n  9 c1 mid 0 c=1p");
}

TEST(AgentDevices, WhatAFilterCannotBe) {
    Desk desk(example());
    EXPECT_PARTS(desk.refuse("devices", where("nch l<")),
                 "l< has no value. The filter takes parts of names and conditions");
    EXPECT_PARTS(desk.refuse("devices", where("w>5u or l>1u")),
                 "has no `or`, all of it must hold: ask once for each.");
    EXPECT_PARTS(desk.refuse("devices", where("nix>2")), "No device here has a value nix");
    EXPECT_EQ(desk.refuse("devices", at("XLDO.R1")),
              "XLDO.R1 is a device: there is nothing in it.");
    EXPECT_EQ(desk.refuse("devices", R"({"where":"vsource","first":9})"),
              "The list has only 4 entries.");
    EXPECT_EQ(desk.refuse("devices", R"({"path":"inv","first":3})"),
              "The list has only 2 entries.");
}

// A level of a flat netlist is looked at in portions: the diode is in the last one, and only there
// is an `area`
TEST(AgentDevices, InAVeryLargeLevel) {
    string text;
    for (int k = 0; k < 100200; ++k) {
        const string n = std::to_string(k);
        text += "r" + n + " n" + n + " n" + std::to_string(k + 1) + (k % 2 ? " 10\n" : " 20\n");
    }
    const Written deck(text + "d1 n5 0 dio area=3\nv1 n0 0 1\n");
    Desk desk(deck.path);
    EXPECT_EQ(desk.say("devices", where("area>2")),
              "100,202 devices in the top level and all below. 1 fits area>2.\n"
              "the top level:\n"
              "  100202 d1 p=n5 n=0 dio area=3");
    const string many = desk.say("devices", where("r=10"));
    EXPECT_PARTS(many, ". 50,100 fit r=10.\nBy model and size:\n  50,100: resistor value=10\n"
                       "Here are 1 to 100:\nthe top level:\n  3 r1 n1 n2 r=10\n");
    EXPECT_EQ(devices_in(many), 100u);
    EXPECT_PARTS(desk.say("devices", R"({"where":"resistor","first":100151})"),
                 ". 100,200 fit resistor.\nHere are 100,151 to 100,200:\n");
}

TEST(AgentDevices, WhatAnExtractionHasOnANet) {
    Desk desk(deck_path("dspf_included"));
    EXPECT_PARTS(desk.say("devices", where("d=out")), ". 2 fit d=out.\n",
                 "\n  28 MN1 d=MN1:D g=MN1:G s=VSS b=VSS nch W=1u L=100n\n  29 MP1 ");
}

// -------------------------------------------------------------- circuit_values

TEST(AgentValues, WhereAValueComesFrom) {
    Desk desk(example());
    EXPECT_EQ(desk.say("values", at("XOSC.XBUF.MN")),
              "XOSC.XBUF.MN d=y g=a s=vss b=vss nch w=4u l=100n (ldo.sp:13)\n"
              "w = 4u\n"
              "  w = wn, on its line (ldo.sp:13)\n"
              "  wn = 4u, on the line of XOSC.XBUF (ldo.sp:47)\n"
              "l = 100n, on its line (ldo.sp:13)\n"
              "Its model card: nch, nmos, 4 values (ldo.sp:90)\n"
              "(names tells values of the card: vth0, or vth* for all that begin so.)");
    EXPECT_EQ(desk.say("values", at("XOSC.XBUF")), "XOSC.XBUF, cell inv (ldo.sp:12):\n"
                                                   "wn = 4u, on the line of XOSC.XBUF (ldo.sp:47)\n"
                                                   "wp = 8u, on the line of XOSC.XBUF (ldo.sp:47)");
    EXPECT_EQ(desk.say("values"), "The top level:\n"
                                  "vsup = 1.8, a .param of the top level (ldo.sp:9)\n"
                                  "vref = 600m, a .param of the top level (ldo.sp:9)");
    EXPECT_EQ(desk.say("values", at("XLDO")), "XLDO, cell ldo (ldo.sp:70):\nIt has no parameters.");
    // only some of them, also of the model card
    EXPECT_EQ(desk.say("values", R"({"path":"XOSC.XBUF.MN","names":["vto","nix"]})"),
              "XOSC.XBUF.MN d=y g=a s=vss b=vss nch w=4u l=100n (ldo.sp:13)\n"
              "Its model card: nch, nmos, 4 values (ldo.sp:90)\n"
              "vto = 400m, in the model card (ldo.sp:90)\n"
              "There is no value nix here. There are: w, l, level, kp, lambda");
    EXPECT_PARTS(desk.refuse("values", R"({"path":"COUT","names":["w"]})"),
                 "There is no value w here. There are: c");
    EXPECT_EQ(desk.refuse("values", at("XLDO.gate")),
              "XLDO.gate is a net. circuit_net tells what is on it.");
}

TEST(AgentValues, BinsFormulasAndWhatIsMissing) {
    const Written deck(".param wn=2u\n"
                       ".model nch.1 nmos level=54 lmin=20n lmax=50n wmin=100n wmax=2u vth0=0.35\n"
                       ".model nch.2 nmos level=54 lmin=50n lmax=200n wmin=100n wmax=2u vth0=0.4\n"
                       ".model rm r rsh=10\n"
                       ".subckt inv a y w1=1u\n"
                       ".param half='w1/2'\n"
                       "mn y a 0 0 nch w=half l=30n\n"
                       "mp y a vdd vdd pch w=w1 l=30n\n"
                       ".ends\n"
                       "x1 a b inv w1=wn\n"
                       "r1 a 0 rm w=1u l=5u\n"
                       "m9 a b 0 0 nch w=20u l=5u\n"
                       "v1 vdd 0 1\n");
    Desk desk(deck.path);
    EXPECT_EQ(desk.say("values", R"({"path":"x1.mn","names":["w","vth*"]})"),
              "x1.mn d=y g=a s=0 b=0 nch w=1u l=30n (deck.sp:8)\n"
              "w = 1u\n"
              "  w = half, on its line (deck.sp:8)\n"
              "  half = w1/2 = 1u, a .param in x1 (deck.sp:7)\n"
              "  w1 = wn, on the line of x1 (deck.sp:11)\n"
              "  wn = 2u, a .param of the top level (deck.sp:2)\n"
              "Its model card: nch.1, the bin for l=30n (20n to 50n) and w=1u (100n to 2u), nmos, "
              "6 values (deck.sp:3)\n"
              "vth0 = 350m, in the model card (deck.sp:3)");
    EXPECT_PARTS(desk.say("values", at("m9")),
                 "\nIt has no model card. None of the 2 bins nch.N holds L=5e-6, W=2e-5.");
    EXPECT_PARTS(desk.say("values", at("x1.mp")),
                 "\nIt has no model card. No NMOS or PMOS card pch, nor bins pch.N, ");
    // (told with the names of the tools and of the files as the agent knows them)
    EXPECT_PARTS(desk.say("values", at("r1")),
                 "\nr has no value: rm is a model (.model rm r at deck.sp:5): the value comes from "
                 "the model card\n",
                 "\nIts model card: rm, r, 1 value (deck.sp:5)\n");
}

TEST(AgentValues, ADeviceOfAPdkIsACell) {
    const Files pdk = {{"pdk.lib", "* pdk\n.subckt nch_mac d g s b l=30n w=100n multi=1 sa=0\n"
                                   "m1 d g s b nch l=l w=w\n.ends\n"
                                   ".model nch nmos level=1 vto=0.3\n"}};
    const Written deck(".include 'pdk.lib'\n.param wn=400n\n"
                       ".subckt inv a y vss\nxmn y a vss vss nch_mac w='wn*2' sa=90n\n.ends\n"
                       "x1 a b 0 inv\n",
                       pdk);
    Desk desk(deck.path);
    EXPECT_EQ(desk.say("values", at("x1.xmn")),
              "x1.xmn, cell nch_mac (pdk.lib:2), with the transistor x1.xmn.m1 in it:\n"
              "w = 800n\n"
              "  w = wn*2 = 800n, on the line of x1.xmn (deck.sp:5)\n"
              "  wn = 400n, a .param of the top level (deck.sp:3)\n"
              "sa = 90n, on the line of x1.xmn (deck.sp:5)\n"
              "l = 30n, the default of the cell of x1.xmn (pdk.lib:2)\n"
              "multi = 1, the default of the cell of x1.xmn (pdk.lib:2)\n"
              "Its model card: nch, nmos, 2 values (pdk.lib:5)\n"
              "(names tells values of the card: vth0, or vth* for all that begin so.)");
}

// A file that only defines cells: also of a device that is right in a top cell
TEST(AgentValues, TheModelCardOfADeviceInATopCell) {
    const Written deck(".model nch nmos level=1 vto=0.5\n"
                       ".subckt inv a y\nm1 y a 0 0 nch w=1u l=1u\n.ends\n"
                       ".subckt top a y\nm1 y a 0 0 nch w=2u l=1u\nx1 a y inv\n.ends\n");
    Desk desk(deck.path);
    for (const string path : {"top.m1", "top.x1.m1"}) {
        EXPECT_PARTS(desk.say("values", R"({"path":")" + path + R"(","names":["vto"]})"),
                     "\nIts model card: nch, nmos, 2 values (deck.sp:2)\n"
                     "vto = 500m, in the model card (deck.sp:2)");
    }
}

// -------------------------------------------------------------- circuit_checks

TEST(AgentChecks, OfAllOrOfALevel) {
    Desk desk(example(), example_listing());
    EXPECT_EQ(desk.say("checks", at("error_amp")),
              "0 errors, 2 warnings, 0 notes in XLDO.XAMP (cell error_amp) and all below it:\n"
              "warning: The gate of MPD2 is open. Its net pd_n has no other connection. "
              "[XLDO.XAMP.MPD2, cell error_amp, ldo.sp:67]\n"
              "warning: MN0, the tail current of the differential pair MN1, MN2, is not in "
              "saturation. Vds is 0.144 mV, Vdsat is 213 mV. [XLDO.XAMP.MN0, cell error_amp, "
              "ldo.sp:60]");
    EXPECT_PARTS(desk.say("checks"), "0 errors, 4 warnings, 0 notes:\n",
                 "\nwarning: The bulk of MPB is on vss. ");
    EXPECT_EQ(desk.say("checks", at("inv")),
              "The checks find nothing in XOSC.XI2 (cell inv) and all below it.");
    // (1 is not behind the end of an empty list)
    EXPECT_EQ(desk.say("checks", R"({"path":"inv","first":1})"), desk.say("checks", at("inv")));
    EXPECT_EQ(desk.refuse("checks", R"({"first":5})"), "The list has only 4 entries.");
}

// What has to match is also looked for in a level with very many elements
TEST(AgentChecks, AMirrorAmongVeryManyElements) {
    const Written deck(
        "ib vdd b 1u\nm1 b b 0 0 nch w=1u l=1u\n"
        "m2 o b 0 0 nch w=1u l=2u\nro vdd o 1\n" +
        many(25000, [](const string& k,
                       const string& next) { return "r" + k + " n" + k + " n" + next + " 1"; }) +
        "v1 vdd 0 1\n.model nch nmos\n.end\n");
    EXPECT_PARTS(Desk(deck.path).say("checks", of_kind("matching")),
                 "\nwarning: The current mirror m1, m2 has two lengths. ");
}

TEST(AgentChecks, OfOneKind) {
    Desk desk(example(), example_listing());
    EXPECT_EQ(lines_of(desk.say("checks", R"({"kind":"open gate"})")).size(), 2u);
    EXPECT_EQ(desk.say("checks", R"({"kind":"warnings"})"), desk.say("checks"));
    EXPECT_EQ(desk.refuse("checks", R"({"kind":"error"})"),
              "No check here is of the kind error. There are: 1 open gate, 1 wrong bulk, 1 bulk "
              "current, 1 saturation.");
}

// What is wrong with the pins of a block is found in the level above, and the block tells it, too
TEST(AgentChecks, OfThePinsOfABlock) {
    const string cells = ".subckt sw d s b\nm1 d g s b pch w=2u l=1u\nr1 g 0 1k\n.ends\n"
                         ".subckt pair p s b\nx1 p s s sw\nx2 p s b sw\n.ends\n",
                 uses = "x3 out vdd vdd pair\nx4 out vdd 0 pair\nr1 out 0 10k\n";
    const Written deck(cells + uses + "v1 vdd 0 1\n");
    Desk desk(deck.path);
    const string found = "On the line of x4 itself, in the level above:\n"
                         "warning: The PMOS bulks in x4 are on 0. They are on its pin b. "
                         "[x4, deck.sp:11]\n";
    EXPECT_EQ(desk.say("checks", at("X4")),
              found + "The checks find nothing in x4 (cell pair) and all below it.");
    EXPECT_TRUE(ends_with(desk.say("level", at("x4")) + "\n", "\n8 x2 d=p s=s b=b sw\n" + found));
    for (const char* path : {"x3", "x4.x2", "pair"}) {
        EXPECT_TRUE(starts_with(desk.say("checks", at(path)), "The checks find nothing in "))
            << path;
    }
    // Without a top level the level above is a cell
    const Written library(cells + ".subckt both out vdd\n" + uses + ".ends\n");
    Desk both(library.path);
    EXPECT_PARTS(both.say("checks", at("both.x4")),
                 "On the line of both.x4 itself, in the level above:\n"
                 "warning: The PMOS bulks in x4 are on 0. ",
                 "\nThe checks find nothing in both.x4 ");
    EXPECT_PARTS(both.say("checks", at("both")), "in both (cell both) and all below it:\n");
}

TEST(AgentChecks, VeryManyOfThem) {
    // (`ends` resistors with an open one in x1, and an open gate and a pin without a use in x2)
    const auto deck_of = [](int ends) {
        string text = ".subckt load a\n";
        for (int k = 0; k < ends; ++k) text += "r" + word(k) + " a n" + word(k) + " 1k\n";
        return text + ".ends\n"
                      ".subckt gate a y\nm1 y a 0 0 nch w=1u l=1u\n"
                      "m2 y open 0 0 nch w=1u l=1u\n.ends\n"
                      "x1 b load\nx2 b c gate\nv1 b 0 1\n";
    };
    const Written deck(deck_of(1500));
    Desk desk(deck.path);
    const string all = desk.say("checks"), gate = "\nwarning: The gate of m2 is open. ",
                 pin = "\nnote: The pin y of x2 is not used. ";
    EXPECT_PARTS(all,
                 "0 errors, 1 warning, 1,502 notes:\n"
                 "(1,500 one end, 1 open gate, 1 unused, 1 models; kind picks one of these. Here "
                 "are 1 to 80 of 1,503.)" +
                     gate);
    EXPECT_EQ(lines_of(all).size(), 82u);
    EXPECT_PARTS(desk.say("checks", R"({"first":1501})"), " Here are 1,501 to 1,503 of 1,503.)\n",
                 pin);
    EXPECT_PARTS(desk.say("checks", of_kind("unused")), " notes:" + pin);
    // Of one kind only the first ones are kept. All are counted, and the other kinds are whole
    const Written more(deck_of(10100));
    Desk full(more.path);
    EXPECT_PARTS(full.say("checks", of_kind("one end")),
                 "0 errors, 1 warning, 10,102 notes:\n"
                 "(Only the first 10,000 of 10,100 of this kind are known here.)\n"
                 "(10,100 one end. Here are 1 to 80 of 10,000.)\nnote: One end of ra is open. ");
    EXPECT_PARTS(full.say("checks", of_kind("Open_Gate")), " notes:" + gate);
    EXPECT_PARTS(full.say("checks", of_kind("unused")), " notes:" + pin);
    EXPECT_EQ(full.refuse("checks", of_kind("matching")),
              "No check here is of the kind matching. There are: 10,100 one end, 1 open gate, 1 "
              "unused, 1 models.");
    // What is in one block
    EXPECT_PARTS(desk.say("checks", at("x2")),
                 "On the line of x2 itself, in the level above:\n"
                 "note: The pin y of x2 is not used.",
                 "\n0 errors, 1 warning, 0 notes in x2 (cell gate) and all below it:\n"
                 "warning: The gate of m2 is open");
}

TEST(AgentChecks, ThoseThatAreAlikeAreOneRow) {
    const auto deck_of = [](int all) {
        string text = ".model nch nmos\nv1 b 0 1\nm1 b open 0 0 nch w=1u l=1u\n";
        for (int k = 0; k < all; ++k) {
            const string n = std::to_string(k);
            text += "m" + n + "x b n<" + n + "> 0 0 nch w=1u l=1u\n";
        }
        return text;
    };
    const Written few(deck_of(4)), many(deck_of(200));
    EXPECT_EQ(lines_of(Desk(few.path).say("checks")).size(), 6u); // (each one by itself)
    Desk desk(many.path);
    const string rows =
        "warning: The gate of m1 is open. Its net open has no other connection. [m1, deck.sp:4]\n"
        "warning: The gate of m{i}x is open. Its net n<{i}> has no other connection. [m{i}x, "
        "deck.sp:{i+5}] for i=0..199 (200 of them)";
    EXPECT_EQ(desk.say("checks"),
              "0 errors, 201 warnings, 0 notes:\n(201 open gate; kind picks one of these. Those "
              "that are alike are in one row.)\n" +
                  rows);
    EXPECT_PARTS(desk.say("level"), "\nChecks here:\n" + rows);
}
