// The query `level_info`: what one level has in it, with its buses and arrays as one row each. A
// level is also written out again from its rows: they are the lines of the netlist.
#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "signal_kit.h"
#include "text/number_text.h"
#include "unfold.h"

using namespace signal_kit;
using std::string;

namespace {

LevelInfo level_of(const Net& net, const string& path) {
    return net.level_info(path, all_page()).get();
}
Texts lines(const LevelInfo& level) { return texts_of(level.lines.items); }

// `mosfet nch 3`, `lane 2 of 100 transistors`
Texts kinds(const LevelInfo& level) {
    Texts texts;
    for (const LevelKind& kind : level.kinds) {
        string text;
        for (const string& word : {kind.kind, kind.model}) text += word.empty() ? "" : word + " ";
        text += std::to_string(kind.count);
        if (kind.transistors > 0) {
            text += " of " + std::to_string(kind.transistors) + " transistors";
        }
        texts.push_back(text);
    }
    return texts;
}

// `w=1e-6, l=1e-7`
string params(const LevelLine& line) {
    std::vector<std::pair<string, string>> pairs;
    for (const DeviceValue& value : line.params) {
        pairs.emplace_back(value.name,
                           value.is_number ? spice::exact_text(value.number) : value.text);
    }
    return text_of(pairs);
}

const LevelLine& line_of(const LevelInfo& level, const string& name) {
    static const LevelLine none;
    for (const LevelLine& line : level.lines.items) {
        if (line.name == name) return line;
    }
    ADD_FAILURE() << "no row " << name;
    return none;
}

// The lines that the rows stand for: `x1 inv a=n1 y=n2`, with the pins in alphabetic order
Texts written_out(const LevelInfo& level) {
    Texts texts;
    for (const LevelLine& row : level.lines.items) {
        const std::vector<unfold::Values> settings = unfold::settings_of(row.range);
        EXPECT_EQ(settings.size(), row.count) << row.name;
        for (const unfold::Values& values : settings) {
            std::map<string, string> pins;
            for (const PinGroup& group : row.pins) {
                for (const auto& [pin, net] : group.pins) {
                    const Texts names = unfold::names_of(pin, values);
                    const Texts nets = unfold::names_of(net, values);
                    EXPECT_TRUE(nets.size() == 1 || nets.size() == names.size()) << net;
                    for (size_t k = 0; k < names.size(); ++k) {
                        EXPECT_EQ(pins.count(names[k]), 0u) << names[k];
                        pins[names[k]] = nets[nets.size() == 1 ? 0 : k];
                    }
                }
            }
            string text = unfold::name_of(row.name, values) + " " + row.model;
            for (const auto& [pin, net] : pins) text += " " + pin + "=" + net;
            texts.push_back(std::move(text));
        }
    }
    std::sort(texts.begin(), texts.end());
    return texts;
}

} // namespace

TEST(QueryLevelInfo, TheBlocksOfAChip) {
    const Net chip = load_chip();
    const LevelInfo top = level_of(chip, "");
    EXPECT_EQ(top.path, "");
    EXPECT_EQ(top.cell, "(top level)");
    EXPECT_EQ(top.transistors, 318u);
    EXPECT_TRUE(top.ports.empty());
    EXPECT_EQ(kinds(top),
              (Texts{"lane 2 of 100 transistors", "ram 1 of 112 transistors",
                     "ldo 1 of 6 transistors", "vsource 10", "resistor 1", "capacitor 1"}));
    const Texts rows = lines(top);
    ASSERT_GT(rows.size(), 4u);
    // the largest first, with its inputs and its outputs; a bus is one pair
    EXPECT_EQ(rows[0], "xram ram: in wl[{0..3}]=wl[{0..3}], pc=pc; out q[{0..3}]=out[{0..3}]");
    EXPECT_EQ(rows[1], "xl0 lane: in d[{0..3}]=in[{0..3}], ck=ck, en=en; out q[{0..3}]=w[{0..3}]");
    EXPECT_EQ(rows[2], "xl1 lane: in d[{0..3}]=w[{0..3}], ck=ck, en=en; out q[{0..3}]=wl[{0..3}]");
    EXPECT_EQ(rows[3], "xldo ldo: in ref=vref, bias=vb; out out=vreg");
    EXPECT_EQ(top.all_lines, 16u);
}

TEST(QueryLevelInfo, AnArrayIsOneRow) {
    const Net chip = load_chip();
    const LevelInfo lane = level_of(chip, "xl1");
    EXPECT_EQ(lane.path, "xl1");
    EXPECT_EQ(lane.cell, "lane");
    EXPECT_EQ(lane.transistors, 100u);
    EXPECT_EQ(lane.nets, 6u);      // n[0..3], ckb, cki
    EXPECT_EQ(text_of(lane.ports), // (the nets outside)
              "in d[{0..3}]=w[{0..3}], ck=ck, en=en; out q[{0..3}]=wl[{0..3}]");
    EXPECT_EQ(lines(lane), (Texts{"xf{i} ff: in d=n[{i}], ck=cki; out q=q[{i}] for i=0..3",
                                  "xn{i} nd2: in a=d[{i}], b=en; out y=n[{i}] for i=0..3",
                                  "xb1 inv: in a=ck; out y=ckb", "xb2 inv: in a=ckb; out y=cki"}));
    EXPECT_EQ(lane.all_lines, 10u);
    EXPECT_EQ(lines(level_of(chip, "xram")),
              (Texts{"xc{i}_{j} bit: in wl=wl[{i}]; inout bl=bl[{j}], blb=blb[{j}] "
                     "for i=0..3, j=0..3",
                     "xs{i} inv: in a=blb[{i}]; out y=q[{i}] for i=0..3",
                     "mp{i} mosfet pch: pins d=bl[{i}], g=pc, s=vdd, b=vdd for i=0..3",
                     "mq{i} mosfet pch: pins d=blb[{i}], g=pc, s=vdd, b=vdd for i=0..3"}));
    // the same cell as the root of the circuit: nothing is outside
    const Net alone = load_top(repo("tests/decks/signals.sp"), "lane");
    const LevelInfo root = level_of(alone, "");
    EXPECT_EQ(root.cell, "lane");
    EXPECT_EQ(text_of(root.ports), "in d[{0..3}]=d[{0..3}], ck=ck, en=en; out q[{0..3}]=q[{0..3}]");
    EXPECT_EQ(lines(root), lines(lane));
}

TEST(QueryLevelInfo, TheSizesAndTheValues) {
    TempFolder folder;
    const Net net = load_lines(
        folder, "sizes",
        ".param wide=4u\n"
        ".subckt sw d g s b w=1u l=0.1u\nm1 d g s b nch w=w l=l\n.ends\n"
        ".subckt buf a y n=2\nm1 y a 0 0 nch w='n*1u' l=0.1u m=n\nm2 y a vdd vdd pch w=2u l=0.1u "
        "nf=4\n.ends\n"
        "xb a y buf n=3 m=2\nxs d g s 0 sw w=wide m=5\nm3 d g s 0 nch w=wide l=0.2u nf=2 ad=1p\n"
        "r1 a y 10k\nc1 a 0 2p m=3\nl1 a y 1n\ni1 0 a 1u\ne1 e 0 a 0 3\n"
        "vp a 0 dc 1 ac 1 pulse(0 1 1n 1n 1n 5n 10n)\nr2 a y '1k*wide*1e6'\n");
    const LevelInfo top = level_of(net, "");
    EXPECT_EQ(params(line_of(top, "xb")), "n=3, m=2");            // as written, for an instance
    EXPECT_EQ(params(line_of(top, "xs")), "w=4e-6, l=1e-7, m=5"); // of the transistor in it
    EXPECT_EQ(text_of(line_of(top, "xs")), "xs mosfet sw: pins d=d, g=g, s=s, b=0");
    EXPECT_EQ(params(line_of(top, "m3")), "w=4e-6, l=2e-7, nf=2"); // (not its layout)
    EXPECT_EQ(params(line_of(top, "r1")), "r=10000");
    EXPECT_EQ(params(line_of(top, "r2")), "r=4000");
    EXPECT_EQ(params(line_of(top, "c1")), "c=2e-12, m=3");
    EXPECT_EQ(params(line_of(top, "l1")), "l=1e-9");
    EXPECT_EQ(params(line_of(top, "i1")), "dc=1e-6");
    EXPECT_EQ(params(line_of(top, "e1")), "gain=3");
    EXPECT_EQ(params(line_of(top, "vp")), "dc=1, ac=1, pulse=0 1 1e-9 1e-9 1e-9 5e-9 1e-8");
    // those of this instance
    EXPECT_EQ(params(line_of(level_of(net, "xb"), "m1")), "w=3e-6, l=1e-7, m=3");
    EXPECT_EQ(params(line_of(level_of(net, "xb"), "m2")), "w=2e-6, l=1e-7, nf=4");
}

// Lines that differ in a value are not one row, and each line is in exactly one of them.
TEST(QueryLevelInfo, WrittenOutItIsTheNetlist) {
    TempFolder folder;
    string netlist;
    Texts want;
    const auto add = [&](const string& name, const string& cell, const Texts& pins,
                         const Texts& nets) {
        netlist += name;
        std::map<string, string> sorted;
        for (size_t k = 0; k < nets.size(); ++k)
            netlist += " " + nets[k], sorted[pins[k]] = nets[k];
        netlist += " " + cell + "\n";
        string text = name + " " + cell;
        for (const auto& [pin, net] : sorted) text += " " + pin + "=" + net;
        want.push_back(text);
    };
    const auto num = [](int n) { return std::to_string(n); };
    Texts ports;
    for (int k = 15; k >= 0; --k) ports.push_back("d[" + num(k) + "]");
    for (int k = 0; k < 4; ++k) ports.push_back("en" + num(k));
    netlist = ".subckt word " + joined(ports, " ") + "\n";
    for (const string& port : ports) netlist += "x" + num(netlist.size()) + " " + port + " z inv\n";
    netlist += ".ends\n";
    for (int b = 0; b < 6; ++b) {
        // a bus that is turned round, one that goes on in the next block, and some bits tied
        Texts nets;
        for (int k = 0; k < 16; ++k) {
            nets.push_back(b == 4 && k > 9 ? "0" : "q<" + num(16 * b + (b % 2 ? k : 15 - k)) + ">");
        }
        for (int k = 0; k < 4; ++k) nets.push_back(k == b ? "vdd" : "sel_" + num(k));
        add("xw" + num(b), "word", ports, nets);
    }
    for (int k = 0; k < 70; ++k) {
        if (k % 9 == 5) continue; // gaps
        const string cell = k % 7 == 3 ? "nr2" : "nd2";
        add("xg" + num(k), cell, {"a", "b", "y"},
            {"q<" + num(k) + ">", k < 40 ? "p" + num(k / 8) : "ck", "y" + num(k + 100)});
    }
    for (int k = 0; k < 20; ++k) {
        add("xr" + num((k * 7) % 20), "inv", {"a", "y"}, {"y" + num(k), "z0" + num(k % 10)});
    }
    std::sort(want.begin(), want.end());
    const LevelInfo top = level_of(load_lines(folder, "buses", netlist), "");
    Texts found;
    for (const string& text : written_out(top)) {
        if (text != "vdd  1=vdd 2=0") found.push_back(text);
    }
    EXPECT_EQ(found, want);
    EXPECT_EQ(top.all_lines, want.size() + 1);
    EXPECT_LT(top.lines.items.size(), want.size() / 2);
}

// A source of 0 V joins two nets, and the level still has them as its lines name them.
TEST(QueryLevelInfo, NetsAsTheyAreWritten) {
    TempFolder folder;
    const Net net = load_lines(folder, "names",
                               "vss vss 0 0\nvm out outm 0\n"
                               ".subckt buf a y vp vn\nmn y a vn vn nch\nmp y a vp vp pch\n.ends\n"
                               ".subckt two a y gnda\nx1 a m vdd gnda buf\nx2 m y vdd gnda buf\n"
                               ".ends\n"
                               "x1 in out vss two\nx2 outm q vss two\nv2 x2.m probe 0\n");
    const LevelInfo top = level_of(net, "");
    EXPECT_EQ(text_of(line_of(top, "x1")), "x1 two: in a=in; out y=out; supply gnda=vss");
    EXPECT_EQ(text_of(line_of(top, "x2")), "x2 two: in a=outm; out y=q; supply gnda=vss");
    EXPECT_EQ(text_of(line_of(top, "v2")), "v2 vsource: pins 1=x2.m, 2=probe");
    EXPECT_EQ(text_of(level_of(net, "x2.x2").ports), "in a=x2.m; out y=q; supply vp=vdd, vn=vss");
}

TEST(QueryLevelInfo, AnExtractionWithoutItsWires) {
    TempFolder folder;
    string lines_text = ".subckt chain in out\n";
    for (int k = 0; k < 8; ++k) {
        const string n = std::to_string(k), next = std::to_string(k + 1);
        lines_text += "mn" + n + " n" + next + "#d n" + n + "#g 0 0 nch w=1u l=0.1u\n" + //
                      "mp" + n + " n" + next + "#e n" + n + "#h vdd vdd pch w=2u l=0.1u\n";
    }
    int value = 1000;
    for (int k = 0; k <= 8; ++k) {
        const string n = std::to_string(k), net = k == 0 ? "in" : k == 8 ? "out" : "n" + n;
        for (const char* piece : {"#d", "#e", "#g", "#h"}) {
            const bool is_drain = piece[1] < 'f';
            if ((k == 0 && is_drain) || (k == 8 && !is_drain)) continue;
            lines_text += string("r") + n + piece[1] + " n" + n + piece + " " + net + " 11." +
                          std::to_string(++value) + "\n";
        }
        lines_text += "c" + n + " " + net + " 0 1." + std::to_string(++value) + "f\n";
    }
    const Net net = load_lines(folder, "wires", lines_text + ".ends\nx1 a b chain\n");
    const LevelInfo chain = level_of(net, "x1");
    EXPECT_EQ(chain.wire_resistors, 32u);
    EXPECT_EQ(chain.wire_capacitors, 9u);
    EXPECT_EQ(chain.all_lines, 16u);
    EXPECT_EQ(chain.nets, 7u);
    EXPECT_EQ(text_of(chain.ports), "in in=a; out out=b");
    EXPECT_EQ(lines(chain),
              (Texts{"mn0 mosfet nch: pins d=n1, g=in, s=0, b=0",
                     "mp0 mosfet pch: pins d=n1, g=in, s=vdd, b=vdd",
                     "mn{i} mosfet nch: pins d=n{i+1}, g=n{i}, s=0, b=0 for i=1..6",
                     "mp{i} mosfet pch: pins d=n{i+1}, g=n{i}, s=vdd, b=vdd for i=1..6",
                     "mn7 mosfet nch: pins d=out, g=n7, s=0, b=0",
                     "mp7 mosfet pch: pins d=out, g=n7, s=vdd, b=vdd"}));
}

TEST(QueryLevelInfo, WhatIsNoCellOfTransistors) {
    TempFolder folder;
    const Net net = load_lines(
        folder, "odd",
        // the resistor of a PDK, and two cells with resistors that a designer has drawn
        ".subckt rpoly a b\nr1 a m 50\nr2 m b 50\nc1 m 0 1f\n.ends\n"
        ".subckt term a b\nr1 a 0 50\nr2 b 0 50\n.ends\n"
        ".subckt snub a b\nr1 a m 50\nr2 m b 50\nc1 m 0 1f\n.ends\n"
        ".subckt coils a b\nl1 a 0 1n\nl2 b 0 2n\nk1 l1 l2 0.5\n.ends\n"
        ".subckt empty a b\n.ends\n"
        "x1 p r term\nx2 p q rpoly\nx3 p q coils\nx4 p q empty\nx5 p nosuch\nx6 p q nosuch2 w=1\n"
        "x7 d g s 0 nch_lvt w=1u l=30n\nx8 p q snub\n");
    const LevelInfo top = level_of(net, "");
    EXPECT_EQ(text_of(line_of(top, "x1")), "x1 term: inout a=p, b=r");
    EXPECT_EQ(text_of(line_of(top, "x2")), "x2 resistor rpoly: pins a=p, b=q");
    EXPECT_EQ(text_of(line_of(top, "x8")), "x8 snub: inout a=p, b=q");
    EXPECT_EQ(text_of(line_of(top, "x3")), "x3 coils: inout a=p, b=q");
    EXPECT_EQ(text_of(line_of(top, "x4")), "x4 empty: unused a=p, b=q");
    // what the deck does not have
    EXPECT_EQ(text_of(line_of(top, "x5")), "x5 instance nosuch: pins n1=p");
    EXPECT_EQ(text_of(line_of(top, "x6")), "x6 instance nosuch2: pins n1=p, n2=q");
    EXPECT_EQ(text_of(line_of(top, "x7")), "x7 mosfet nch_lvt: pins d=d, g=g, s=s, b=0");
    EXPECT_EQ(lines(level_of(net, "x3")),
              (Texts{"l1 inductor: pins 1=a, 2=0", "l2 inductor: pins 1=b, 2=0", "k1 k: "}));
    EXPECT_EQ(top.caveats[0], "the deck has no subckt and no card of `nch_lvt` (N transistor): "
                              "what they are is read from their names");
    EXPECT_EQ(ends(back(net, "", "r")), (Texts{"constant 1: r"}));
    EXPECT_EQ(ends(back(net, "", "q")), (Texts{"unknown 3: x5.n1, x6.n1, x6.n2"}));
}

TEST(QueryLevelInfo, PagesAndErrors) {
    const Net chip = load_chip();
    const Texts all = lines(level_of(chip, ""));
    for (const size_t size : {1, 3, 7, 100}) {
        Texts found;
        Page page = page_of_size(size);
        for (;;) {
            const LevelInfo part = chip.level_info("", page).get();
            EXPECT_EQ(part.lines.total, all.size());
            EXPECT_EQ(part.all_lines, 16u);
            for (const string& text : lines(part)) found.push_back(text);
            if (!part.lines.has_next) break;
            page = page_after(size, part.lines.next_cursor);
        }
        EXPECT_EQ(found, all) << size;
    }
    EXPECT_TRUE(chip.level_info("xz").failed_with(QueryError::Kind::NotFound));
    EXPECT_TRUE(chip.level_info("vdd").failed_with(QueryError::Kind::BadArgument));
    EXPECT_TRUE(chip.level_info("", page_after(5, "x")).failed_with(QueryError::Kind::BadArgument));
}

// Transistors that are no M line have their sizes too, so those of other sizes are other rows.
TEST(QueryLevelInfo, TheSizesOfTransistorsWithoutTheirPdk) {
    TempFolder folder;
    const Net net = load_lines(folder, "sizes",
                               "x1 d1 g 0 0 nch_mac w=1u l=30n\nx2 d2 g 0 0 nch_mac w=2u l=30n\n"
                               "x3 d3 g 0 0 nch_mac w=2u l=30n\nx4 d4 g 0 0 nch_mac w=2u l=30n\n");
    const LevelInfo level = level_of(net, "");
    EXPECT_EQ(params(line_of(level, "x1")), "w=1e-6, l=3e-8");
    EXPECT_EQ(params(line_of(level, "x{i}")), "w=2e-6, l=3e-8");
}

// A list is one value, and two ports of one name are one pin with the nets of both.
TEST(QueryLevelInfo, AnAnswerHasEachNameOnce) {
    TempFolder folder;
    const Net net = load_lines(folder, "twice",
                               ".subckt nch_rf d g s b b\nm1 d g s b nch w=1u l=1u\n.ends\n"
                               "c5 a 0 poly 1p 2p 3p\nr5 a 0 1k scale=3 scale=5\n"
                               "xd a b c d e nch_rf\n");
    const LevelInfo level = level_of(net, "");
    for (const DeviceValue& value : line_of(level, "c5").params) {
        if (value.name != "poly") continue;
        EXPECT_EQ(value.list, (std::vector<double>{1e-12, 2e-12, 3e-12}));
    }
    EXPECT_EQ(params(line_of(level, "r5")), "r=1000, scale=5");
    const string text = to_json(level);
    EXPECT_NE(text.find("\"poly\":[1e-12,2e-12,3e-12]"), string::npos) << text;
    EXPECT_NE(text.find("\"s\":\"c\",\"b\":\"d, e\"}"), string::npos) << text;
}
