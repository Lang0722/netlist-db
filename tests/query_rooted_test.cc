// A session with another root on the same parse, and answers with the names as they are written:
// what a program that shows a netlist of cells alone asks.
#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "signal_kit.h"

using namespace signal_kit;
using std::string;

namespace {

// As Virtuoso writes a netlist for LVS: cells alone, each with its supplies as nets of a comment
const char* const kCellsAlone = "* cells\n"
                                ".subckt INV A Y\n"
                                "MN Y A GND! GND! nch w=1u l=0.1u\n"
                                "MP Y A VDD! VDD! pch w=2u l=0.1u\n"
                                ".ends\n"
                                ".subckt BUF In Out\n"
                                "XI0 In Mid INV\n"
                                "XI1 Mid Out INV\n"
                                "R9 Mid Tap 1k\n"
                                ".ends\n"
                                ".subckt TOP Din Dout\n"
                                "XB<0> Din Net1 BUF\n"
                                "XB<1> Net1 Dout BUF\n"
                                ".ends\n";

Net rooted(const Net& net, const string& cell, std::vector<string> globals) {
    Root root;
    for (const spice::SubcktDef& def : net.session().netlist().top.subckts) {
        if (def.name() == cell) root.def = &def;
    }
    EXPECT_NE(root.def, nullptr) << cell;
    root.name = cell;
    root.globals = std::move(globals);
    return Net(net.session().rooted_at(std::move(root)));
}

Net load_as_written(const TempFolder& folder, const string& text) {
    LoadOptions options;
    options.path = folder.write("cells.cdl", text).string();
    options.title_line = spice::TitleLine::Yes;
    options.as_written = true;
    return load(options);
}

} // namespace

TEST(QueryRooted, AnotherRootOfOneParse) {
    const TempFolder folder;
    const Net cells = load_as_written(folder, kCellsAlone);
    EXPECT_EQ(cells.session().root_kind(), RootKind::None);
    const Net top = rooted(cells, "TOP", {"VDD!", "GND!"});
    EXPECT_EQ(top.session().root_kind(), RootKind::Subckt);
    EXPECT_EQ(top.session().root_name(), "TOP");
    EXPECT_EQ(&top.session().netlist(), &cells.session().netlist());

    // (`GND!` is the ground of HSPICE already)
    const SignalTraceInfo trace = back(top, "", "Dout");
    EXPECT_EQ(trace.net, "TOP.Dout");
    EXPECT_EQ(steps(trace), (Texts{"1 TOP.Dout < TOP.XB<1> BUF.Out(In=TOP.Net1)",
                                   "2 TOP.Net1 < TOP.XB<0> BUF.Out(In=TOP.Din)"}));
    EXPECT_EQ(ends(trace), Texts{"port 1: TOP.Din"});

    // A cell below is a root as well, and the first one still answers
    const Net buf = rooted(cells, "BUF", {"VDD!"});
    EXPECT_EQ(steps(back(buf, "", "out")), (Texts{"1 BUF.Out < BUF.XI1 INV.Y(A=BUF.Mid) inverts",
                                                  "2 BUF.Mid < BUF.XI0 INV.Y(A=BUF.In) inverts"}));
    EXPECT_EQ(steps(back(top, "xb<0>", "MID")),
              Texts{"1 TOP.XB<0>.Mid < TOP.XB<0>.XI0 INV.Y(A=TOP.Din) inverts"});
}

TEST(QueryRooted, NamesOfEveryLevelThatNoGlobalLineHas) {
    const TempFolder folder;
    const Net cells = load_as_written(folder, kCellsAlone);
    // Without them each instance has a net `VDD!` of its own
    EXPECT_EQ(rooted(cells, "TOP", {}).session().circuit().shared_nodes.size(), 1u);
    const Net top = rooted(cells, "TOP", {"VDD!", "gnd!", "vdd!"});
    const std::vector<std::string_view>& shared = top.session().circuit().shared_nodes;
    ASSERT_EQ(shared.size(), 2u);
    EXPECT_EQ(shared[1], "VDD!");
    const NetSummary supply = top.net_summary("", "vdd!", all_page()).get();
    EXPECT_EQ(supply.net, "VDD!");
    EXPECT_EQ(supply.pins, 8u);
}

TEST(QueryRooted, NamesAsTheyAreWritten) {
    const TempFolder folder;
    const string text = string(kCellsAlone) + "XTop In Out TOP\nVs In 0 1\n";
    const Net chip = load_as_written(folder, text);
    EXPECT_EQ(chip.session().root_kind(), RootKind::TopLevel);
    EXPECT_EQ(steps(ahead(chip, "xtop.xb<0>", "mid")),
              (Texts{"1 XTop.Net1 < XTop.XB<0>.XI1 INV.Y(A=XTop.XB<0>.Mid) inverts",
                     "2 Out < XTop.XB<1> BUF.Out(In=XTop.Net1)"}));
    const LevelInfo level = chip.level_info("XTOP.XB<1>", all_page()).get();
    EXPECT_EQ(level.path, "XTop.XB<1>");
    EXPECT_EQ(texts_of(level.lines.items),
              (Texts{"XI0 INV: in A=In; out Y=Mid", "XI1 INV: in A=Mid; out Y=Out",
                     "R9 resistor: pins 1=Mid, 2=Tap"}));
    const NetSummary net = chip.net_summary("xtop.xb<1>", "mid", all_page()).get();
    EXPECT_EQ(net.net, "XTop.XB<1>.Mid");
    EXPECT_EQ(texts_of(net.parts.items), (Texts{"XTop.XB<1>.XI0 INV Y 2", "XTop.XB<1>.XI1 INV A 2",
                                                "XTop.XB<1>.R9 resistor 1 1"}));

    // The same deck for the other programs: in lower case
    LoadOptions options;
    options.path = folder.file("cells.cdl");
    const Net lower = load(options);
    EXPECT_EQ(steps(back(lower, "xtop.xb<0>", "mid")),
              Texts{"1 xtop.xb<0>.mid < xtop.xb<0>.xi0 INV.y(a=in) inverts"});
}
