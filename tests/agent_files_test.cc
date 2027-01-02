// The tools that take another file: circuit_compare reads another version of the netlist, and
// circuit_save_cell writes cells into a file of their own.
#include <gtest/gtest.h>

#include <algorithm>
#include <string>

#include "agent/difference.h"
#include "agent_kit.h"

using namespace agent_kit;
using std::string;

namespace {

// The text of the example with one part of it in another way
string example_with(const Files& changes) {
    string text = read_file(example());
    for (const auto& [from, to] : changes) {
        EXPECT_TRUE(contains(text, from)) << from;
        text = replaced(text, from, to);
    }
    return text;
}

string file_is(const string& file, const string& more = "") {
    return R"({"file":")" + file + "\"" + more + "}";
}

Texts names_in(const TempFolder& folder) {
    Texts names;
    for (const auto& one : std::filesystem::directory_iterator(folder.path())) {
        names.push_back(one.path().filename().string());
    }
    std::sort(names.begin(), names.end());
    return names;
}

} // namespace

// ------------------------------------------------------------- circuit_compare

TEST(AgentCompare, CellByCellAndWhatItDidToTheChecks) {
    TempFolder folder;
    folder.write("old.sp", read_file(example()));
    folder.write("new.sp",
                 example_with({{"MPD2 mirror pd_n", "MPD2 mirror pdb"}, {"w=50u", "w=60u"}}));
    Desk desk(folder.file("new.sp"));
    EXPECT_EQ(desk.say("compare", file_is("old.sp")),
              "new.sp, compared with the older old.sp (was → now):\n"
              "Cell ldo (XLDO): 1 difference\n"
              "  changed MPASS (line 73): w 50u → 60u\n"
              "Cell error_amp (XLDO.XAMP): 1 difference\n"
              "  changed MPD2 (line 67): g pd_n → pdb\n"
              "Gone from the checks: 1\n"
              "- warning: The gate of MPD2 is open. Its net pd_n has no other connection. "
              "[XLDO.XAMP.MPD2, cell error_amp, old.sp:67]");
    // only one cell, by its name or an instance: then without the checks
    for (const char* cell : {"ldo", "XLDO"}) {
        EXPECT_EQ(desk.say("compare", file_is("old.sp", string(R"(,"cell":")") + cell + "\"")),
                  "new.sp, compared with the older old.sp (was → now):\n"
                  "Cell ldo (XLDO): 1 difference\n"
                  "  changed MPASS (line 73): w 50u → 60u");
    }
    EXPECT_EQ(desk.say("compare", file_is("old.sp", R"(,"cell":"inv")")),
              "new.sp, compared with the older old.sp (was → now):\n"
              "Nothing is different in inv. It is in: ldo, error_amp");
    EXPECT_PARTS(desk.refuse("compare", file_is("none.sp")), "none.sp");
    EXPECT_EQ(desk.refuse("compare"), "file is missing.");
}

// The name of a cell in which nothing is different, and why
// (one of them is different, and it is the last one)
TEST(AgentCompare, VeryManyMeasures) {
    const auto text = [](const string& last) {
        return "* many\nv1 a 0 1\nr1 a 0 1k\n.tran 1n 10n\n" +
               many(1500, [](const string& k,
                             const string&) { return ".meas tran m" + k + " avg v(a)"; }) +
               last + "\n.end\n";
    };
    TempFolder folder;
    folder.write("old.sp", text(".meas tran last avg v(a)"));
    folder.write("new.sp", text(".meas tran last max v(a)"));
    EXPECT_PARTS(Desk(folder.file("new.sp")).say("compare", file_is("old.sp")),
                 ".meas tran last avg v(a) → .meas tran last max v(a)");
}

TEST(AgentCompare, ACellWithoutADifference) {
    const string cell = ".subckt buf a y\nr1 a y 1k\n.ends\n", use = "x1 in out buf\nv1 in 0 1\n";
    TempFolder folder;
    folder.write("old.sp", "* old\n" + cell + ".subckt was a y\nr1 a y 1k\n.ends\n" + use +
                               "x2 out n2 was\n");
    folder.write("new.sp", "* new\n" + cell + ".subckt now a b y\nc1 a y 1p\nc2 b y 1p\n.ends\n" +
                               use + "x5 in n7 n8 now\n");
    Desk desk(folder.file("new.sp"));
    const auto said = [&](const string& name) {
        return lines_of(desk.say("compare", file_is("old.sp", ",\"cell\":\"" + name + "\"")))[1];
    };
    EXPECT_EQ(said("buf"), "Nothing is different in buf. It is in: the top level");
    EXPECT_EQ(said("x1"), "Nothing is different in buf. It is in: the top level");
    EXPECT_EQ(said("now"), "now is new: the older netlist does not have this cell.");
    EXPECT_EQ(said("x5"), "now is new: the older netlist does not have this cell.");
    EXPECT_EQ(said("WAS"), "WAS is gone: only the older netlist has this cell.");
    EXPECT_EQ(desk.refuse("compare", file_is("old.sp", R"(,"cell":"buff")")),
              "Nothing in the netlist is called buff. Similar names: cell buf");
    Desk same(folder.file("old.sp"));
    EXPECT_EQ(lines_of(same.say("compare", file_is("old.sp", R"(,"cell":"top")")))[1],
              "Nothing is different in the top level.");
    // (the cell of an instance that got another name)
    folder.write("new.sp", "* new\n" + cell + ".subckt now a y\nr1 a y 2k\n.ends\n" + use +
                               "x2 out n2 now\n");
    Desk other(folder.file("new.sp"));
    for (const char* name : {"now", "was"}) {
        EXPECT_EQ(lines_of(other.say("compare",
                                     file_is("old.sp", string(R"(,"cell":")") + name + "\"")))[1],
                  "Cell now (x2, it was was): 1 difference");
    }
}

// An M line can have its length and width without their names. `.option wl`: the width comes first
TEST(AgentCompare, SizesWithoutNames) {
    TempFolder folder;
    const auto said = [&](const string& was, const string& now) {
        folder.write("old.sp", "* old\nm1 d g 0 0 nch " + was + "\n");
        folder.write("new.sp", "* new\nm1 d g 0 0 nch " + now + "\n");
        Texts lines = lines_of(Desk(folder.file("new.sp")).say("compare", file_is("old.sp")));
        EXPECT_EQ(lines.back(), "The checks find nothing new.");
        return Texts(lines.begin() + 1, lines.end() - 1);
    };
    const string top = "The top level: 1 difference", option = "line none → .option wl";
    EXPECT_EQ(said("1u 20u", "l=1u w=20u"), Texts{"The circuit is the same."});
    EXPECT_EQ(said("1u 20u", "20u 1u\n.option wl"), Texts{option});
    EXPECT_EQ(said("1u 20u", "1u 10u"), (Texts{top, "  changed m1 (line 2): w 20u → 10u"}));
    EXPECT_EQ(said("20u 1u\n.option wl", "10u 1u\n.option wl"),
              (Texts{top, "  changed m1 (line 2): w 20u → 10u"}));
    EXPECT_EQ(said("1u 20u", "1u 20u\n.option wl"),
              (Texts{top, "  changed m1 (line 2): w 20u → 1u; l 1u → 20u", option}));
}

TEST(AgentCompare, AllThatCanBeDifferent) {
    TempFolder folder;
    folder.write("old.sp", "* old\n.param vdd=1.8 wn=1u\n"
                           ".subckt inv a y vdd vss wp='2*wn'\n"
                           "MN y a vss vss nch w=wn l=0.1u ad=1p\n"
                           "MP y a vdd vdd pch w=wp l=0.1u\n.ends\n"
                           "VDD vdd 0 'vdd'\n"
                           "X1 in out vdd 0 inv\nX2 out n2 vdd 0 inv wp=3u\nR5 n2 0 10k\n"
                           ".model nch nmos level=1 vto=0.4\n.model pch pmos level=1\n"
                           ".tran 1p 10n\n.end\n");
    folder.write("new.sp", "* new\n.param vdd=1.6 wn=1u\n"
                           ".subckt inv a y vdd vss wp='3*wn'\n"
                           // (another order, and numbers in another way: no difference)
                           "MP y a vdd vdd pch w=wp l=100n\n"
                           "MN y a vss vss nch w=wn l=0.1u ad=2p\n.ends\n"
                           "VDD vdd 0 'vdd'\n"
                           "X1 in out vdd 0 inv\nX2 out n2 vdd 0 inv wp=4u m=2\nRR5 n2 0 10000\n"
                           "X4 n2 n9 vdd 0 inv\n"
                           ".model nch nmos level=1 vto=0.45\n.model pch pmos level=1\n"
                           ".tran 2p 10n\n.end\n");
    Desk desk(folder.file("new.sp"));
    EXPECT_EQ(desk.say("compare", file_is("old.sp")),
              "new.sp, compared with the older old.sp (was → now):\n"
              "The top level: 3 differences\n"
              "  changed X2 (line 9): wp 3u → 4u; m 1 → 2\n"
              "  new X4 (line 11): a=n2 y=n9 vdd=vdd vss=0 inv\n"
              "  renamed R5 → RR5 (line 10)\n"
              "Cell inv (X1, 3 copies): 2 differences\n"
              "  parameter wp '2*wn' → '3*wn'\n"
              "  changed MN (line 5): values of the layout\n"
              "parameter vdd 1.8 → 1.6\n"
              "model nch vto 400m → 450m\n"
              "line .tran 1p 10n → .tran 2p 10n\n"
              "The checks find 1 new:\n"
              "- note: The output y of X4 is not used. Its net n9 has no other connection. [X4, "
              "new.sp:11]");
    Desk same(folder.file("old.sp"));
    EXPECT_EQ(same.say("compare", file_is(folder.file("old.sp"))),
              "old.sp, compared with the older old.sp (was → now):\n"
              "The circuit is the same.\n"
              "The checks find nothing new.");
}

TEST(AgentCompare, ManyDifferencesInParts) {
    string was, now;
    for (int k = 0; k < 150; ++k) {
        // (two rows that are not alike, or else one line would stand for them)
        const string line =
            "r" + std::to_string(k * 7 % 150) + " n" + std::to_string(k * k % 97) + " 0 ";
        was += line + std::to_string(k + 1) + "k\n";
        now += line + std::to_string(k + 2) + "k\n";
    }
    TempFolder folder;
    folder.write("old.sp", "* old\n" + was + "v1 n0 0 1\n");
    folder.write("new.sp", "* new\n" + now + "v1 n0 0 1\n");
    Desk desk(folder.file("new.sp"));
    const string head = desk.say("compare", file_is("old.sp"));
    EXPECT_PARTS(head, "\nThe top level: 150 differences\n", "\n  changed r0 (line 2): r 1k → 2k\n",
                 "\n  … and 90 more (go on with cell: top, first: 61)\n");
    const string rest = desk.say("compare", file_is("old.sp", R"(,"cell":"top","first":141)"));
    EXPECT_EQ(lines_of(rest).size(), 12u);
    EXPECT_PARTS(rest, "\nThe top level: 150 differences\n  changed r",
                 " (line 142): r 141k → 142k\n");
    EXPECT_EQ(desk.refuse("compare", file_is("old.sp", R"(,"cell":"top","first":151)")),
              "The list has only 150 entries.");
}

// An array whose transistors all got another width, and with it what the checks find new
TEST(AgentCompare, DifferencesThatAreAlike) {
    string was, now;
    for (int k = 0; k < 64; ++k) {
        const string number = std::to_string(k);
        const string line = "mn" + number + " bl" + number + " ";
        was += line + "wl 0 0 nch l=0.1u w=1u\n";
        now += line + "open" + number + " 0 0 nch l=0.1u w=2u\n";
    }
    const string end = "v1 wl 0 1\nr1 wl 0 1k\n.model nch nmos\n.end\n";
    TempFolder folder;
    folder.write("old.sp", "* old\n" + was + end);
    folder.write("new.sp", "* new\n" + now + end);
    EXPECT_EQ(Desk(folder.file("new.sp")).say("compare", file_is("old.sp")),
              "new.sp, compared with the older old.sp (was → now):\n"
              "The top level: 64 differences\n"
              "  changed mn{i} (line {i+2}): w 1u → 2u; g wl → open{i} for i=0..63 (64 of them)\n"
              "The checks find 64 new:\n"
              "- warning: The gate of mn{i} is open. Its net open{i} has no other connection. "
              "[mn{i}, new.sp:{i+2}] for i=0..63 (64 of them)");
}

// Where the checks have very many of one kind, those are compared that are there, and no others
TEST(AgentCompare, VeryManyChecks) {
    // `ends` resistors with an open end; the first ten have none when `is_short`
    const auto deck_of = [](int ends, bool is_short, const string& more) {
        string text = "* deck\n.model nch nmos\nv1 a 0 1\n";
        for (int k = 0; k < ends; ++k) {
            text += "r" + word(k) + " a " + (is_short && k < 10 ? "0" : "n" + word(k)) + " 1k\n";
        }
        return text + more + ".end\n";
    };
    TempFolder folder;
    folder.write("old.sp", deck_of(1500, false, ""));
    folder.write("new.sp", deck_of(1500, true, ""));
    const string news = Desk(folder.file("new.sp")).say("compare", file_is("old.sp"));
    EXPECT_PARTS(news, "\nGone from the checks: 10\n- note: One end of ra is open. ");
    EXPECT_FALSE(contains(news, "The checks find")) << news;
    // (only the first 10,000 of a kind are known)
    folder.write("old.sp", deck_of(10100, false, ""));
    folder.write("new.sp", deck_of(10101, false, "m1 a open 0 0 nch w=1u l=1u\n"));
    EXPECT_PARTS(Desk(folder.file("new.sp")).say("compare", file_is("old.sp")),
                 "\nThe checks find 1 new:\n- warning: The gate of m1 is open. ",
                 "\nNot compared, as there are too many of them: one end (10,100 before, 10,101 "
                 "now)");
}

// Of a cell with other pins and the same elements
TEST(AgentCompare, OnlyThePins) {
    const auto deck_of = [](const string& pins, const string& nets) {
        return "* deck\n.subckt load a b " + pins + "\nr1 a b 1k\nr2 b 0 1k\n.ends\nx1 n1 n2 " +
               nets + " load\nv1 n1 0 1\n.end\n";
    };
    TempFolder folder;
    folder.write("old.sp", deck_of("c", "0"));
    folder.write("new.sp", deck_of("c d", "0 n1"));
    EXPECT_PARTS(Desk(folder.file("new.sp")).say("compare", file_is("old.sp")),
                 "\nCell load (x1): 1 difference\n  ports: new d\n");
}

// What only the operating point of one of them tells is no difference
TEST(AgentCompare, WithAnOperatingPoint) {
    Desk desk(example(), example_listing());
    EXPECT_PARTS(desk.say("checks"), "is not in saturation");
    EXPECT_EQ(desk.say("compare", file_is("ldo.sp")),
              "ldo.sp, compared with the older ldo.sp (was → now):\n"
              "The circuit is the same.\n"
              "The checks find nothing new.");
}

// The workbench compares with a version of its history: its texts take the place of the files
TEST(AgentCompare, WithTextsInPlaceOfTheFiles) {
    TempFolder folder;
    folder.write("text", example_with({{"w=50u", "w=40u"}}));
    spice::query::LoadOptions options;
    options.path = example();
    options.stand_ins = {{example(), folder.file("text")}};
    string fault, text;
    const auto was = spice::agent::Netlist::load(options, {}, fault);
    ASSERT_NE(was, nullptr) << fault;
    Desk desk(example());
    spice::agent::Bench bench = desk.bench();
    const spice::agent::Earlier earlier{*was, "“Tape-out”", options.stand_ins};
    ASSERT_TRUE(spice::agent::difference_text(bench, earlier, {}, text)) << text;
    EXPECT_EQ(text, "ldo.sp, compared with “Tape-out” (was → now):\n"
                    "Cell ldo (XLDO): 1 difference\n"
                    "  changed MPASS (line 73): w 40u → 50u\n"
                    "The checks find nothing new.");
}

// ----------------------------------------------------------- circuit_save_cell

TEST(AgentSaveCell, ForATestbench) {
    TempFolder folder;
    folder.write("notes.txt", "mine");
    folder.write("verify/error_amp/keep.txt", "");
    Desk desk(example(), example_listing());
    const string file = folder.file("verify/error_amp/error_amp.sp"),
                 amp = desk.say("save_cell", file_is(file, R"(,"cells":["XLDO.XAMP"])"));
    EXPECT_PARTS(amp,
                 file + " has the cell error_amp, 1 cell that it uses and what they need, in 21 "
                        "lines. A testbench in the same folder takes it so:\n"
                        ".include 'error_amp.sp'\n"
                        "xdut inp inn out vbn pd vdd vss error_amp\n"
                        "Its ports, and what they are on in the circuit (XLDO.XAMP): "
                        "inp = XLDO.vfb (in, 406.2m V), ",
                 "vdd = vin (supply, 1.8 V), vss = 0 (supply, 0 V)\nNot in it, ",
                 " its temperature (25 °C)");
    const string saved = read_file(file);
    EXPECT_TRUE(starts_with(saved, "* Written by netlist-db (")) << saved;
    EXPECT_PARTS(saved, "): the cell error_amp of ", "\n.subckt inv ", "\n.subckt error_amp ",
                 "\n.model pch ");
    // The netlist that it makes is one that can be read, with the values of the circuit
    folder.write("verify/error_amp/tb.sp",
                 "* tb\n.include 'error_amp.sp'\n"
                 "xdut inp inn out vbn pd vdd vss error_amp\nv1 vdd 0 1.8\n");
    Desk bench(folder.file("verify/error_amp/tb.sp"));
    EXPECT_PARTS(bench.say("level", R"({"path":"xdut"})"),
                 " MN0 d=tail g=vbn s=vss b=vss nch w=4u l=500n m=2\n");

    // It can be written again, but not over what somebody has put into it since
    desk.level = "XLDO.XAMP"; // (the one that is open is saved)
    EXPECT_PARTS(desk.say("save_cell", file_is(file)),
                 " in 21 lines. It took the place of the one that this tool had written there. A ");
    folder.write("verify/error_amp/error_amp.sp", saved + "vmine a 0 1\n");
    EXPECT_PARTS(desk.refuse("save_cell", file_is(file)),
                 "error_amp.sp is there already, and it is no file of this kind, or somebody has "
                 "changed it: take another name");
    EXPECT_TRUE(ends_with(read_file(file), "\nvmine a 0 1\n"));
}

TEST(AgentSaveCell, WhatCannotBeSaved) {
    TempFolder folder;
    folder.write("notes.txt", "mine");
    Desk desk(example());
    for (const char* none : {"", R"(,"cells":[""])"}) {
        EXPECT_EQ(desk.refuse("save_cell", file_is(folder.file("top.sp"), none)),
                  "No cell is open: name the one to save in cells.");
    }
    EXPECT_PARTS(desk.refuse("save_cell", file_is(folder.file("top.sp"), R"(,"cells":["top"])")),
                 "The top level is no cell");
    EXPECT_EQ(desk.refuse("save_cell", file_is(folder.file("nix.sp"), R"(,"cells":["inv","nix"])")),
              "Nothing in the netlist is called nix.");
    EXPECT_PARTS(desk.refuse("save_cell", file_is(folder.file("notes.txt"), R"(,"cells":["inv"])")),
                 "notes.txt is there already");
    EXPECT_EQ(desk.refuse("save_cell", R"({"cells":["inv"]})"), "file is missing.");
    EXPECT_EQ(names_in(folder), Texts{"notes.txt"});
    EXPECT_EQ(read_file(folder.file("notes.txt")), "mine");
}

// Values that a formula of the level above gives; supplies of all levels; what the netlist
// includes; a line that gets long
TEST(AgentSaveCell, WhatTheCellNeedsFromTheNetlist) {
    string pins;
    for (int k = 0; k < 40; ++k) pins += " data" + std::to_string(k);
    const Written deck(".global vdd!\n.param wide=2\n.lib 'pdk.lib' tt\n"
                       ".subckt drv a y" +
                           pins +
                           " w1=1u\n"
                           "mp y a vdd! vdd! pch w=w1 l=30n\nmx y b 0 0 lost\n.ends\n"
                           "x1 in out" +
                           pins +
                           " drv w1='wide*1.5u'\n"
                           "v1 vdd! 0 0.9\n.tran 1n 1u\n.temp 85\n.end\n",
                       {{"pdk.lib", "* pdk\n.lib tt\n.model pch pmos level=1\n.endl tt\n"}});
    Desk desk(deck.path);
    const string text = desk.say("save_cell", file_is("drv.sp", R"(,"cells":["x1"])"));
    EXPECT_PARTS(replaced(text, "\n+", ""), "\nxdut a y" + pins + " drv w1=3u\n");
    for (const string& line : lines_of(text)) {
        if (starts_with(line, "xdut") || starts_with(line, "+")) {
            EXPECT_LE(line.size(), 101u) << line;
        }
    }
    EXPECT_PARTS(text,
                 "\nNets of all levels, which need a source in the testbench if the cell uses "
                 "them: vdd!\n",
                 "\nIt includes: " + deck.folder.file("pdk.lib") + " tt\n",
                 "\nIt uses what the netlist does not show here, so the simulator has to find it: "
                 "lost\n",
                 "its temperature (85 °C)");
}

TEST(AgentSaveCell, SeveralWithTheValuesThatEachHasInTheCircuit) {
    const Written deck(
        ".option parhier=local\n.model nch nmos level=1\n"
        ".subckt dac out vss code=0 r=1k trim=0 load=0\nr1 out vss 'r*(1+code+trim+load)'\n.ends\n"
        ".param spread=agauss(0,5m,3)\n"
        ".subckt buf a y vdd vss dvt=0\nm1 y a vss vss nch w=wn l=1u delvto=dvt\n.ends\n"
        ".subckt chip a y vdd vss wn=2u\nx1 a y vdd vss buf dvt='10m+spread'\n"
        "x2 y vss dac code=1048575 r='temper*1.23456789' trim=1013 load=20000\n.ends\n"
        "xc in out vdd 0 chip wn=3u\nv1 vdd 0 1\n.mosra reltotaltime=1e8\n.op\n.end\n");
    Desk desk(deck.path);
    Texts lines =
        lines_of(desk.say("save_cell", file_is("both.sp", R"(,"cells":["xc.x1","xc.x2"])")));
    ASSERT_FALSE(lines.empty());
    lines.pop_back(); // (what is not in it)
    EXPECT_EQ(lines,
              (Texts{"both.sp has the cells buf, dac and what they need, in 11 lines. A testbench "
                     "in the same folder takes it so:",
                     ".include 'both.sp'", "xdut1 a y vdd vss buf dvt=10m wn=3u",
                     "xdut2 out vss dac code=1048575 r=30.86419725 trim=1013 load=20k",
                     "With another temperature the netlist gives r another value than this one.",
                     "In a Monte Carlo analysis the netlist gives dvt a random value in each run. "
                     "This one is the nominal value.",
                     "Commands of the netlist that are not in it: .mosra",
                     "The ports of xdut1, and what they are on in the circuit (xc.x1): a = in "
                     "(in), y = out (inout), vdd = vdd, vss = 0 (supply)",
                     "The ports of xdut2, and what they are on in the circuit (xc.x2): out = out, "
                     "vss = 0"}));
}
