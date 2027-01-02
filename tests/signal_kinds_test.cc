// Which device a line stands for (src/signal/kinds.h): the cells around the transistors, resistors
// and diodes of a design kit, and the cells that a designer has drawn.
#include "signal/kinds.h"

#include <gtest/gtest.h>

#include <map>
#include <string>
#include <vector>

#include "query/show.h"
#include "spice/design.h"
#include "temp_folder.h"

using namespace spice;
using namespace spice::signal;
using std::string;

namespace {

using Kept = std::map<string, string>;

// `mosfet n`, `bjt p`, `resistor`; `block`, or `missing` for one that the netlist does not have
string word(const DeviceKind& kind, std::string_view line) {
    if (kind.is_block()) return kind.does == Does::Cell ? "block" : "missing";
    return query::kind_name(kind.line, line) + (kind.type == 0 ? "" : string(" ") + kind.type);
}

// What the lines of the top level of a netlist are
Kept kinds_of(const string& text, const ElabOptions& options = ElabOptions()) {
    const TempFolder folder;
    const Design design({folder.write("deck.sp", "* test\n" + text).string()}, ParseOptions(),
                        options);
    EXPECT_TRUE(design.has_circuit);
    const Kinds kinds(design.circuit);
    Kept found;
    kinds.for_each_line(
        *design.circuit.root().cell,
        [&](const ElementLine& line, const std::vector<NodeId>&, const DeviceKind& kind) {
            found[string(line.name())] = word(kind, line.name());
        });
    return found;
}
// What the only line `x1` is
string kind_of(const string& text) { return kinds_of(text)["x1"]; }

// A text that a foundry has encrypted. Read as a netlist it would end cells and define things
const char* const kSecret = ".prot freelib\n{x'(9=.subckt \n+ ')}\nM1 ;{ '=(\n.ends\n.unprot\n";

} // namespace

TEST(SignalKinds, MostLinesSayIt) {
    EXPECT_EQ(kinds_of("m1 d g s b any w=1u l=1u\nq1 c b e npn_mod\nj1 d g s jn\nr1 a 0 1k\n"
                       "l1 a 0 1n\nl2 b 0 1n\nc1 a 0 1p\nd1 a 0 dio\nv1 a 0 1\ni1 b 0 1\n"
                       "e1 c 0 a b 2\nk1 l1 l2 0.5\nt1 a 0 b 0 z0=50 td=1n\nx1 a b any_cell\n"
                       ".model any pmos\n.model npn_mod npn\n.model jn njf\n.model dio d\n"),
              (Kept{{"m1", "mosfet p"},
                    {"q1", "bjt n"},
                    {"j1", "jfet n"},
                    {"r1", "resistor"},
                    {"l1", "inductor"},
                    {"l2", "inductor"},
                    {"c1", "capacitor"},
                    {"d1", "diode"},
                    {"v1", "vsource"},
                    {"i1", "isource"},
                    {"e1", "e"},
                    {"k1", "k"},
                    {"t1", "t"},
                    {"x1", "missing"}}));
}

// However much of its cell the netlist has, the designer has placed one transistor
TEST(SignalKinds, TheTransistorOfADesignKit) {
    const string size = " w=1u l=30n nf=1\n";
    const auto cell = [&](const string& name, const string& inside) {
        return ".subckt " + name + " d g s b" + size + inside + ".ends\n";
    };
    const Kept ways = {
        {"the file of the foundry is not there", ""},
        {"all of the cell is encrypted", kSecret},
        {"the inside of the cell is encrypted", cell("nch_mac", kSecret)},
        {"its model is in the cell",
         cell("nch_mac", "m0 d g s b core w=w l=l\n.model core nmos level=54\n")},
        {"its model is nowhere", cell("nch_mac", "m0 d g s b core w=w l=l\n")},
        {"an empty cell, as in a CDL export", cell("nch_mac", "")},
        {"with its parasitics",
         cell("nch_mac", "m0 d1 g1 s1 b core w=w l=l\nrd d d1 1\nrg g g1 5\nrs s s1 1\n"
                         "db b d1 ndio area=1p\ncgd g1 d1 1f\n")},
        {"ports with numbers",
         ".subckt nch_mac 1 2 3 4" + size + "m0 1 2 3 4 core w=w l=l\n.ends\n"},
        {"a cell in the cell", cell("inner", "m0 d g s b core w=w l=l\n") +
                                   cell("nch_mac", "x0 d g1 s b inner w=w l=l\nxr g g1 rgate\n")},
        {"two in parallel: the channel and its edges",
         cell("nch_mac", "m0 d g s b core w=w l=l\nm1 d g s b edge w=1n l=l\n"
                         ".model core nmos level=54\n.model edge nmos level=54\n")},
    };
    for (const auto& [way, text] : ways) {
        EXPECT_EQ(kind_of(text + "x1 out in 0 0 nch_mac w=2u l=60n\n"), "mosfet n") << way;
    }
    // the wells around an RF transistor are pins after the bulk
    EXPECT_EQ(kind_of("x1 out in 0 0 vdd 0 pmos_rf_6t wr=2u lr=60n nr=16\n"), "mosfet p");
    EXPECT_EQ(kind_of("x1 a b c d e f 0 nmos_7 w=1u l=1u\n"), "missing");
}

// What a cell with one transistor needs to be one: a sign that no designer's cell has
TEST(SignalKinds, WhatSpeaksForATransistor) {
    const auto with = [](const string& first_line, const string& inside) {
        return kind_of(".subckt " + first_line + "\n" + inside + ".ends\nx1 1 2 3 0 " +
                       first_line.substr(0, first_line.find(' ')) + "\n.model any pmos\n");
    };
    const string alone = "m1 p1 p2 p3 p4 any w=1u l=1u\n";
    EXPECT_EQ(with("cell p1 p2 p3 p4", alone), "block");
    EXPECT_EQ(with("cell p1 p2 p3 p4 w=1u l=1u", alone), "mosfet p");           // the size of one
    EXPECT_EQ(with("cell d g s b", "m1 d g s b any\n"), "mosfet p");            // its ports
    EXPECT_EQ(with("pch_core p1 p2 p3 p4", alone), "mosfet p");                 // its name
    EXPECT_EQ(with("cell p1 p2 p3 p4", alone + ".model x pmos\n"), "mosfet p"); // a model

    // with something else in it, it has to have two of them
    const string with_load = alone + "r1 p1 top 1k\n", named = "m1 d g s b any\nr1 d top 1k\n";
    EXPECT_EQ(with("cell p1 p2 p3 p4 w=1u l=1u", with_load), "block");
    EXPECT_EQ(with("cell d g s b", named), "block");
    EXPECT_EQ(with("pch_amp p1 p2 p3 p4", with_load), "block");
    EXPECT_EQ(with("pch_core p1 p2 p3 p4 w=1u l=1u", with_load), "mosfet p");
    EXPECT_EQ(with("cell d g s b w=1u l=1u", named), "mosfet p");

    // and the pins where an M line has them, but for its drain and source
    EXPECT_EQ(with("cell p3 p2 p1 p4 w=1u l=1u", alone), "mosfet p");
    EXPECT_EQ(with("cell p1 p3 p2 p4 w=1u l=1u", alone), "block");
    EXPECT_EQ(with("pch_core b d g s w=1u l=1u", "m1 d g s b any w=w l=l\n"), "block");
}

TEST(SignalKinds, CellsThatADesignerHasDrawn) {
    const std::vector<string> cells = {
        "switch a b en vss\nm1 a en b vss nch w=1u l=1u\n",
        "nsw a b en vss\nm1 a en b vss nch w=1u l=1u\n",
        "nmos_amp out in vss sub\nm1 out in vss sub nch w=1u l=1u\nr1 vdd out 10k\n",
        "nstack d g s b w=1u l=1u\nm1 d g x b nch w=w l=l\nm2 x g s b nch w=w l=l\n",
        "npair d g s b w=1u l=1u\nm1 d g s b nch w=w l=l\nm2 d g s b nch w=w l=l\n",
        "nfilter a b c d w=1u l=1u\nr1 a b 1k\nc1 b c 1p\nr2 c d 1k\n",
        "nbias a b c d w=1u l=1u\nx1 a b c d pll\n",
        "nlvt_other b d g s w=1u l=1u\n", // (not the order of an M line)
        "nctl a b c d\nr1 a b 1k\n",
        // with the names of other devices
        "res_divider a b c d\nr1 a b 1k\nr2 b c 1k\n",
        "res_tap a b c\nr1 a c 1k\nr2 c b 1k\n",
        "esd_diodes pad vdd vss\nd1 pad vdd dio\nd2 vss pad dio\n",
        "cap_dac a b c\nxc1 a b unit\nxc2 a c unit\n",
        "pnp_ref a b c\nq1 a a c pnp\nq2 a b c pnp\n",
        "pnp_bias a b c\nq1 a a c pnp\nx1 a b c pnp5\n",
        "cap_bank a b\nx1 a b cfmom\nx2 a b cfmom\n",
        "res_trim a b\nx1 a b trim_switch\nr1 a b 1k\n",
        // around one or two resistors, with another name
        "load a b\nr1 a b 1k\n",
        "snubber a b\nr1 a m 10\nr2 m b 10\nc1 m 0 1p\n",
    };
    for (const string& cell : cells) {
        const string name = cell.substr(0, cell.find(' ')), ports = cell.substr(0, cell.find('\n'));
        string nets;
        for (const char c : ports.substr(0, ports.find(" w="))) nets += c == ' ' ? " n" : "";
        for (std::size_t k = 0, n = 0; (k = nets.find(" n", k)) != string::npos; ++n) {
            nets.replace(k, 2, " " + std::to_string(n + 1));
            ++k;
        }
        EXPECT_EQ(kind_of(".subckt " + cell + ".ends\nx1" + nets + " " + name + "\n"), "block")
            << cell;
    }
}

// Those that are no transistors: by the name and the number of pins, if nothing in the cell speaks
// against it
TEST(SignalKinds, OtherDevicesOfADesignKit) {
    const string cells = ".subckt rppoly a b w=1u l=10u\nr1 a b r='l/w*300'\n.ends\n"
                         ".subckt rppoly_m a b sub w=1u l=10u\nr1 a m r='l/w*150'\n"
                         "r2 m b r='l/w*150'\nc1 m sub 1f\n.ends\n"
                         ".subckt cfmom a b bulk nr=10\nc1 a b c='nr*1f'\nc2 a bulk 0.1f\n"
                         "c3 b bulk 0.1f\n.ends\n"
                         ".subckt mimcap t b w=10u l=10u\nc1 t b c='w*l*2e-3'\n.ends\n"
                         ".subckt npn10 c b e s area=1\nq1 c b e s npnmod area=area\n.ends\n"
                         ".subckt ndio_mac p n area=1p\nd1 p n dio area=area\n.ends\n"
                         ".subckt ndio_rf p n w\nd1 p n dio\n.model dio d\n.ends\n"
                         ".subckt ind_sym a b ct\nl1 a m 1n\nr1 m b 1\n.ends\n"
                         ".subckt rhim_ckt a b\nx1 a b rhim_core\n.ends\n"
                         ".subckt pnp_ckt c b e\nx1 c b e pnp5\n.ends\n"
                         ".subckt pnp5 c b e\nq1 c b e pnpmod\n.ends\n";
    const string lines = "x1 1 2 rppoly\nx2 1 2 0 rppoly_m\nx3 1 2 0 cfmom\nx4 1 2 mimcap\n"
                         "x5 1 2 3 0 npn10\nx6 1 2 ndio_mac\nx7 1 2 0 ndio_rf\nx8 1 2 3 ind_sym\n"
                         "x9 1 2 rhim_ckt\nx10 1 2 3 pnp_ckt\n";
    const Kept expected = {{"x1", "resistor"},  {"x2", "resistor"}, {"x3", "capacitor"},
                           {"x4", "capacitor"}, {"x5", "bjt n"},    {"x6", "diode"},
                           {"x7", "diode"},     {"x8", "inductor"}, {"x9", "resistor"},
                           {"x10", "bjt p"}};
    EXPECT_EQ(kinds_of(cells + lines), expected);
    EXPECT_EQ(kinds_of(lines), expected); // (the netlist does not have the kit)
    // with more pins than such a device has
    EXPECT_EQ(kinds_of("x1 1 2 3 4 rppoly\nx2 1 2 3 4 ndio_mac\nx3 1 mimcap\nx4 1 2 npn10\n"),
              (Kept{{"x1", "missing"}, {"x2", "missing"}, {"x3", "missing"}, {"x4", "missing"}}));
}

// The names of a kit are only a few letters, and a netlist has other cells that begin like one
TEST(SignalKinds, ANameThatIsNotSureNeedsASize) {
    EXPECT_EQ(kinds_of("x1 a b c 0 n18 w=1u l=1u\nx2 a b c 0 n33\nx3 a b c n25 w=1u l=1u\n"
                       "x4 a b c 0 nch_mac\nx5 a b c pch_lvt w=1u l=1u\nx6 a b c pch_hvt\n"),
              (Kept{{"x1", "mosfet n"},
                    {"x2", "missing"}, // (any cell)
                    {"x3", "missing"}, // (no bulk)
                    {"x4", "mosfet n"},
                    {"x5", "mosfet p"},
                    {"x6", "missing"}}));
    // the size on one line counts for all with this name
    EXPECT_EQ(kinds_of("x1 a b c 0 n18\nx2 a b c 0 n18 w=1u l=1u\n"),
              (Kept{{"x1", "mosfet n"}, {"x2", "mosfet n"}}));
}

// Its card tells the type of a model, else its name, else the supplies that the bulks are on. So it
// is with the cell around a transistor
TEST(SignalKinds, TheTypeOfATransistor) {
    EXPECT_EQ(
        kinds_of(".model nice pmos\n.model lvt.1 pmos\n.model lvt.2 pmos\n"
                 "m1 a b vdd vdd nice w=1u l=1u\nm2 a b vdd vdd lvt w=1u l=1u\n"
                 "m3 a b vdd vdd hvtpfet w=1u l=1u\nm4 a b 0 0 plvt w=1u l=1u\n"
                 "m5 a b vdd vdd io18 w=1u l=1u\nm6 a b 0 0 io12 w=1u l=1u\n"
                 "m7 a b c c io33 w=1u l=1u\nvdd vdd 0 1\n"
                 ".subckt thick d g s b w=1u l=1u\n" +
                 string(kSecret) +
                 ".ends\n"
                 ".subckt core d g s b w=1u l=1u\nm0 d g s b inner w=w l=l\n.model inner pmos\n"
                 ".ends\n"
                 ".subckt n_in_name d g s b w=1u l=1u\nx0 d g s b core w=w l=l\n.ends\n"
                 "x1 a b vdd vdd thick w=1u l=1u\nx2 a b vdd vdd n_in_name w=1u l=1u\n"),
        (Kept{{"m1", "mosfet p"},
              {"m2", "mosfet p"},
              {"m3", "mosfet p"},
              {"m4", "mosfet p"},
              {"m5", "mosfet p"},
              {"m6", "mosfet n"},
              {"m7", "mosfet"}, // (nothing tells it)
              {"vdd", "vsource"},
              {"x1", "mosfet p"},
              {"x2", "mosfet p"}}));
}

// Cells that nothing calls are what they would be in a circuit, and the top is no device
TEST(SignalKinds, CellsThatNothingCallsAndTheTop) {
    const string text = ".subckt nch_mac d g s b w=1u l=30n\nm0 d g s b nch w=w l=l\n.ends\n"
                        ".subckt inv a y vss\nx1 y a vss vss nch_mac\n.ends\n";
    const TempFolder folder;
    ElabOptions all;
    all.unreached = true;
    const Design design({folder.write("deck.sp", "* test\n" + text).string()}, ParseOptions(), all);
    const Kinds kinds(design.circuit);
    Kept cells;
    for (CellId id = 0; id < design.circuit.cells.size(); ++id) {
        const SubcktDef* def = design.circuit.cells[id].def;
        cells[def == nullptr ? "" : string(def->name())] = word(kinds.of_cell(id), "x");
    }
    EXPECT_EQ(cells, (Kept{{"", "block"}, {"inv", "block"}, {"nch_mac", "mosfet n"}}));

    ElabOptions top;
    top.subckt = "nch_mac";
    EXPECT_EQ(kinds_of(text, top), (Kept{{"m0", "mosfet n"}}));
}

// Where the pins of a device are on its line
TEST(SignalKinds, ThePins) {
    const TempFolder folder;
    const Design design({folder
                             .write("deck.sp", "* test\nx1 d g s b nch_mac w=1u l=1u\n"
                                               "x2 c b e npn_10\nr1 a b 1k\n")
                             .string()});
    const Kinds kinds(design.circuit);
    std::map<string, std::vector<int>> pins;
    kinds.for_each_line(
        *design.circuit.root().cell,
        [&](const ElementLine& line, const std::vector<NodeId>&, const DeviceKind& kind) {
            pins[string(line.name())] = {kind.first, kind.gate, kind.second, kind.body};
        });
    const int none = DeviceKind::kNone;
    EXPECT_EQ(pins["x1"], (std::vector<int>{0, 1, 2, 3}));
    EXPECT_EQ(pins["x2"], (std::vector<int>{0, 1, 2, none}));
    EXPECT_EQ(pins["r1"], (std::vector<int>{0, none, 1, none}));
}
