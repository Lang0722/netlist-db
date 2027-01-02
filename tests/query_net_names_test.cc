// Tests of the nets that an extraction has cut to pieces: their names (src/query/net_names.h), and
// the subckt of Calibre for the wires of each net (src/signal/wires.h).
#include <gtest/gtest.h>

#include <string>

#include "signal_kit.h"

using namespace signal_kit;
using std::string;

namespace {

// Two inverters. The wires of each net are in a subckt, those between two nets beside the
// transistors.
const char* const kTwo = ".subckt PM_two%A 1 4 7\n"
                         "r1 1 2 12.345\n"
                         "r2 2 4 20.123\n"
                         "r3 2 7 21.456\n"
                         "c1 2 0 0.12345f\n"
                         ".ends\n"
                         ".subckt PM_two%n1 3 4 5 6 9\n"
                         "r1 3 1 1.2345\n"
                         "r2 1 4 2.3456\n"
                         "r3 1 5 20.345\n"
                         "r4 5 6 7.8912\n"
                         "c1 1 9 0.23456f\n"
                         ".ends\n"
                         ".subckt PM_two%Y 1 2 5\n"
                         "r1 1 2 3.4567\n"
                         "r2 2 5 4.5678\n"
                         "c1 5 0 0.34567f\n"
                         ".ends\n"
                         ".subckt two A Y VSS\n"
                         "mM0 N_n1_M0_d N_A_M0_g VSS VSS nch w=1u l=0.1u\n"
                         "mM1 N_n1_M1_d N_A_M1_g vdd vdd pch w=2u l=0.1u\n"
                         "mM2 N_Y_M2_d N_n1_M2_g VSS VSS nch w=1u l=0.1u\n"
                         "mM3 N_Y_M3_d N_n1_M3_g vdd vdd pch w=2u l=0.1u\n"
                         "x_PM_two%A A N_A_M0_g N_A_M1_g PM_two%A\n"
                         "x_PM_two%n1 N_n1_M0_d N_n1_M1_d N_n1_M2_g N_n1_M3_g VSS PM_two%n1\n"
                         "x_PM_two%Y N_Y_M2_d N_Y_M3_d Y PM_two%Y\n"
                         "cc_1 N_A_M0_g N_Y_M2_d 0.045678f\n"
                         "cc_2 N_n1_M2_g N_Y_M3_d 0.056789f\n"
                         ".ends\n";

LevelInfo level_of(const Net& net, const string& path) {
    return net.level_info(path, all_page()).get();
}

} // namespace

TEST(QueryNetNames, TheSubcktsOfTheWires) {
    TempFolder folder;
    const Net net = load_lines(folder, "two", string(kTwo) + "x1 a out 0 two\n");
    const LevelInfo level = level_of(net, "x1");
    EXPECT_EQ(text_of(level.ports), "in a=a; out y=out; supply vss=0");
    EXPECT_EQ(level.nets, 1u);
    EXPECT_EQ(level.wire_resistors, 9u);
    EXPECT_EQ(level.wire_capacitors, 5u);
    EXPECT_EQ(level.all_lines, 4u);
    EXPECT_EQ(texts_of(level.lines.items), (Texts{"mm0 mosfet nch: pins d=n1, g=a, s=vss, b=vss",
                                                  "mm1 mosfet pch: pins d=n1, g=a, s=vdd, b=vdd",
                                                  "mm2 mosfet nch: pins d=y, g=n1, s=vss, b=vss",
                                                  "mm3 mosfet pch: pins d=y, g=n1, s=vdd, b=vdd"}));
    EXPECT_EQ(level.caveats,
              (Texts{"9 resistors below 1 kOhm and 5 capacitors in `two` are read as wires of an "
                     "extraction: the nodes that the resistors join are one net, and no signal "
                     "goes through the capacitors",
                     "a net that the extraction cut has the name that is in those of its pieces: "
                     "`n1` of `n_n1_m0_d` (`net_summary` lists the pieces of a net)"}));
}

TEST(QueryNetNames, ANetByItsNameOrByThatOfAPiece) {
    TempFolder folder;
    const Net net = load_lines(folder, "two", string(kTwo) + "x1 a out 0 two\n");
    for (const auto& [scope, name] : {std::pair{"x1", "n1"}, {"", "x1.N1"}, {"x1", "N_n1_M2_g"}}) {
        const SignalTraceInfo trace = back(net, scope, name);
        EXPECT_EQ(trace.net, "x1.n1") << name;
        EXPECT_EQ(steps(trace), (Texts{"1 x1.n1 < x1 transistors(mm0.g=a) inverts"})) << name;
    }
    const NetSummary summary = net.net_summary("x1", "n1", all_page()).get();
    EXPECT_EQ(summary.net, "x1.n1");
    EXPECT_EQ(summary.names,
              (Texts{"x1.n_n1_m0_d", "x1.n_n1_m1_d", "x1.n_n1_m2_g", "x1.n_n1_m3_g"}));
    EXPECT_EQ(summary.pins, 6u);
    EXPECT_EQ(summary.wires, 4u);
    // (the pins of its subckt are pieces of the net, so they are left out)
    EXPECT_EQ(
        texts_of(summary.parts.items),
        (Texts{"x1.cc_2 capacitor 1 1", "x1.mm0 mosfet nch d 1", "x1.mm1 mosfet pch d 1",
               "x1.mm2 mosfet nch g 1", "x1.mm3 mosfet pch g 1", "x1.x_pm_two%n1 PM_two%n1 1"}));
    Texts gates;
    const auto found = net.devices("", "mosfet", all_page(), {"g=x1.n1"}).get();
    for (const DeviceRow& device : found.devices.items) gates.push_back(device.path);
    EXPECT_EQ(gates, (Texts{"x1.mm2", "x1.mm3"}));
}

// One capacitor is enough there to be that of a wire. The testbench keeps its own.
TEST(QueryNetNames, TheCapacitorsOfTheTestbench) {
    TempFolder folder;
    const Net net = load_lines(folder, "two",
                               string(kTwo) + "x1 a out 0 two\nvin in 0 1\ncac in a 1.2345p\n"
                                              "rb a bias 123k\nvb bias 0 0.5\n");
    EXPECT_EQ(
        steps(back(net, "", "out")),
        (Texts{"1 out < x1 two.y(a=a)", "2 a < resistor(rb.2=bias)", "2 a < capacitor(cac.1=in)"}));
}

TEST(QueryNetNames, ACellOfARealLibrary) {
    const Net net = load_top(repo("tests/decks/asap7_extracted.sp"), "INVx1_ASAP7_75t_R");
    const LevelInfo level = level_of(net, "");
    EXPECT_EQ(text_of(level.ports), "in a=a; out y=y; supply vss=vss, vdd=vdd");
    EXPECT_EQ(texts_of(level.lines.items),
              (Texts{"m0 mosfet nmos_rvt: pins d=y, g=a, s=vss, b=vss",
                     "m1 mosfet pmos_rvt: pins d=y, g=a, s=vdd, b=vdd"}));
    EXPECT_EQ(steps(back(net, "", "y")), (Texts{"1 y < transistors(m0.g=a) inverts"}));
    EXPECT_EQ(steps(ahead(net, "", "a")), (Texts{"1 y < transistors(m0.g=a) inverts"}));
}

// The name of a net is between `N_` and the line with the pin. Where that would name two nets, the
// answers keep the names of the pieces.
TEST(QueryNetNames, TheNamesInThePieces) {
    TempFolder folder;
    const Net net = load_lines(folder, "pieces",
                               ".subckt top IN OUT\n"
                               "mM1 N_M1_A_M1_d N_IN_M1_g 0 0 nch w=1u l=0.1u\n"
                               "mM2 N_M1_A_M2_d N_IN_M2_g vdd vdd pch w=2u l=0.1u\n"
                               "XI0 N_M1_A_XI0_A N_Z_XI0_Y inv\n"
                               "XI1 N_Z_XI1_A N_NET5_XI1_Y inv\n"
                               "XI2 N_NET5_XI2_A OUT inv\n"
                               "mM3 N_K_M3_d N_Z_M3_g 0 0 nch w=1u l=0.1u\n"
                               "mM4 N_K_M4_d N_Z_M4_g vdd vdd pch w=2u l=0.1u\n"
                               "mM5 z OUT N_K_M3_d 0 nch w=1u l=0.1u\n"
                               "r1 IN N_IN_M1_g 10.1\nr2 IN N_IN_M2_g 11.2\n"
                               "r3 N_M1_A_M1_d 1 12.3\nr4 1 N_M1_A_M2_d 13.4\n"
                               "r5 1 N_M1_A_XI0_A 14.5\nr6 N_Z_XI0_Y 2 15.6\n"
                               "r7 2 N_Z_M3_g 16.7\nr8 2 N_Z_M4_g 17.8\nr9 2 N_Z_XI1_A 18.9\n"
                               "r10 N_NET5_XI1_Y N_NET5_XI2_A 19.1\n"
                               ".ends\nx1 in out top\n");
    EXPECT_EQ(texts_of(level_of(net, "x1").lines.items),
              (Texts{"xi0 inv: in a=m1_a; out y=n_z_m3_g", "xi1 inv: in a=n_z_m3_g; out y=net5",
                     "xi2 inv: in a=net5; out y=out", "mm1 mosfet nch: pins d=m1_a, g=in, s=0, b=0",
                     "mm2 mosfet pch: pins d=m1_a, g=in, s=vdd, b=vdd",
                     "mm3 mosfet nch: pins d=n_k_m3_d, g=n_z_m3_g, s=0, b=0",
                     "mm4 mosfet pch: pins d=n_k_m4_d, g=n_z_m3_g, s=vdd, b=vdd",
                     "mm5 mosfet nch: pins d=z, g=out, s=n_k_m3_d, b=0"}));
    EXPECT_EQ(back(net, "", "x1.m1_a").net, "x1.m1_a");
    EXPECT_EQ(back(net, "x1", "net5").net, "x1.net5");
    EXPECT_EQ(back(net, "x1", "z").net, "x1.z");
}

// The name of a supply is in those of its pieces too: then a gate can be on one of them, and the
// cell can have a supply of its own.
TEST(QueryNetNames, TheSuppliesInThePieces) {
    TempFolder folder;
    const auto star = [](const string& name, int pins) { // of wires, around a node in the middle
        string nodes, lines;
        for (int k = 1; k <= pins; ++k) {
            nodes += " " + std::to_string(k);
            lines += "r" + std::to_string(k) + " " + std::to_string(k) + " 99 " +
                     std::to_string(k) + ".2345\n";
        }
        return ".subckt PM_reg%" + name + nodes + "\n" + lines + "c1 99 0 1.2345f\n.ends\n";
    };
    const Net net = load_lines(folder, "reg",
                               star("VDDR", 5) + star("VDD", 3) + star("X", 4) +
                                   ".subckt reg VDD VSS G IN OUT EN\n"
                                   "mMP N_VDDR_MP_d G N_VDD_MP_s VDD pch w=100u l=0.1u\n"
                                   "mM1 N_X_M1_d IN VSS VSS nch w=1u l=0.1u\n"
                                   "mM2 N_X_M2_d IN N_VDDR_M2_s N_VDDR_M2_b pch w=2u l=0.1u\n"
                                   "mM3 OUT N_X_M3_g VSS VSS nch w=1u l=0.1u\n"
                                   "mM4 OUT N_X_M4_g N_VDDR_M4_s N_VDDR_M4_b pch w=2u l=0.1u\n"
                                   "mM5 EN N_VDD_M5_g ENI VSS nch w=1u l=0.1u\n"
                                   "mM6 Q ENI VSS VSS nch w=1u l=0.1u\n"
                                   "mM7 Q ENI VDD VDD pch w=1u l=0.1u\n"
                                   "x_PM_reg%VDDR N_VDDR_MP_d N_VDDR_M2_s N_VDDR_M2_b "
                                   "N_VDDR_M4_s N_VDDR_M4_b PM_reg%VDDR\n"
                                   "x_PM_reg%VDD N_VDD_MP_s VDD N_VDD_M5_g PM_reg%VDD\n"
                                   "x_PM_reg%X N_X_M1_d N_X_M2_d N_X_M3_g N_X_M4_g PM_reg%X\n"
                                   ".ends\n"
                                   "vg g 0 0.5\nvin in 0 1\nven en 0 1\n"
                                   "x1 vdd 0 g in out en reg\n");
    EXPECT_EQ(texts_of(level_of(net, "x1").lines.items),
              (Texts{"mmp mosfet pch: pins d=vddr, g=g, s=vdd, b=vdd",
                     "mm1 mosfet nch: pins d=x, g=in, s=vss, b=vss",
                     "mm2 mosfet pch: pins d=x, g=in, s=vddr, b=vddr",
                     "mm3 mosfet nch: pins d=out, g=x, s=vss, b=vss",
                     "mm4 mosfet pch: pins d=out, g=x, s=vddr, b=vddr",
                     "mm5 mosfet nch: pins d=en, g=vdd, s=eni, b=vss",
                     "mm6 mosfet nch: pins d=q, g=eni, s=vss, b=vss",
                     "mm7 mosfet pch: pins d=q, g=eni, s=vdd, b=vdd"}));
    // (what makes a supply is no step by itself, so the trace goes into it)
    const SignalTraceInfo trace = back(net, "", "out");
    EXPECT_EQ(steps(trace), (Texts{"1 out < x1 transistors(mm3.g=x1.x) inverts",
                                   "2 x1.x < x1 transistors(mm1.g=in) inverts"}));
    EXPECT_EQ(trace.supplies, (Texts{"x1.vddr"}));
    EXPECT_EQ(steps(back(net, "x1", "vddr")),
              (Texts{"1 x1.vddr < x1 pass transistor(mmp.s=vdd, mmp.g=g)"}));
    EXPECT_EQ(ends(ahead(net, "", "g")), (Texts{"supply 1: x1.vddr"}));
}

// The block of a DSPF with the name of a `.global` net is that net, if the cell has no such port.
TEST(QueryNetNames, AGlobalSupplyInADspf) {
    TempFolder folder;
    const string cards = "*|NET A 1f\n*|P (A I 0 0 0)\n*|I (MN1:g MN1 g I 0 0 0)\n"
                         "*|I (MP1:g MP1 g I 0 0 0)\nR1 A MN1:g 1.1\nR2 A MP1:g 1.2\n"
                         "*|NET Y 1f\n*|P (Y O 0 0 0)\n*|I (MN1:d MN1 d O 0 0 0)\n"
                         "*|I (MP1:d MP1 d O 0 0 0)\nR3 Y MN1:d 1.3\nR4 Y MP1:d 1.4\n"
                         "*|NET VDD 1f\n*|I (MP1:s MP1 s B 0 0 0)\n*|I (MP1:b MP1 b B 0 0 0)\n"
                         "R5 MP1:s MP1:b 1.5\n"
                         "*|NET VSS 1f\n*|I (MN1:s MN1 s B 0 0 0)\n*|I (MN1:b MN1 b B 0 0 0)\n"
                         "R6 MN1:s MN1:b 1.6\n"
                         "MN1 MN1:d MN1:g MN1:s MN1:b nch w=1u l=0.1u\n"
                         "MP1 MP1:d MP1:g MP1:s MP1:b pch w=2u l=0.1u\n";
    const auto deck = [&](const string& ports, const string& nets) {
        return write_deck(
            folder, "global" + std::to_string(ports.size()),
            {{"main.sp", "* global\n.global vdd vss\n.model nch nmos level=1\n"
                         ".model pch pmos level=1\n.include 'inv.dspf'\n"
                         "x1 a n1" +
                             nets + " binv\nx2 n1 y" + nets +
                             " binv\n"
                             "vdd vdd 0 1\nvss vss 0 0\nva a 0 1\n.end\n"},
             {"inv.dspf", "*|DSPF 1.5\n.subckt binv A Y" + ports + "\n" + cards + ".ends\n"}});
    };
    const Net net = load(deck("", ""));
    EXPECT_EQ(steps(back(net, "", "y")),
              (Texts{"1 y < x2 binv.y(a=n1) inverts", "2 n1 < x1 binv.y(a=a) inverts"}));
    EXPECT_EQ(net.net_summary("", "vdd", all_page()).get().pins, 5u); // (two of each PMOS)
    const Net own = load(deck(" VDD VSS", " vdd vss"));
    EXPECT_EQ(net.net_summary("", "vdd", all_page()).get().pins,
              own.net_summary("", "vdd", all_page()).get().pins);
}
