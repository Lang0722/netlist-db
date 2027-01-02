// Element lines whose model has no `.model` card (`unresolved_model`): one
// diagnostic for each missing name, as a deck without its PDK needs it.
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "query_hier.h"

using namespace query_hier;
using std::string;

namespace {

using Row = std::pair<string, std::uint32_t>;

} // namespace

TEST(MissingModels, OneDiagnosticForEachName) {
    TempFolder folder;
    Net net = load_text(folder, "no_pdk",
                        "* t\n"
                        ".subckt inv a y vdd vss\n"
                        "MP1 y a vdd vdd pch w=1u l=30n\n"
                        "MN1 y a vss vss nch w=1u l=30n\n"
                        ".ends\n"
                        ".subckt unused a\n"
                        "Mu a a 0 0 nch w=1u l=30n\n"
                        "Du a 0 dx\n"
                        ".ends\n"
                        "xa 1 2 3 0 inv\n"
                        "xb 2 1 3 0 inv\n"
                        "Mtop 1 2 0 0 NCH w=1u l=30n\n"
                        "D1 1 0 ndio\n"
                        "Q1 1 2 0 pnp5\n"
                        "Q2 1 2 0 dcard\n"
                        "R1 1 0 rppoly w=1u l=10u\n"
                        "R2 1 0 1k\n"
                        "C1 1 0 cmim w=2u\n"
                        ".model dcard d\n"
                        "V1 1 0 1\n"
                        ".end\n");
    const std::vector<DiagnosticRow> rows = with_code(net, "unresolved_model");
    ASSERT_EQ(levels_and_lines(rows), (std::vector<Row>{{"error", 3},
                                                        {"error", 4},
                                                        {"warning", 8},
                                                        {"error", 13},
                                                        {"error", 14},
                                                        {"error", 16},
                                                        {"error", 18}}))
        << shown(rows);
    EXPECT_EQ(rows[0].message,
              "`MP1` in subckt `inv`: no NMOS or PMOS card `pch`, nor bins `pch.N`, on the "
              "instance path of the MOSFET (first at `xa.MP1`). Line: `MP1 y a vdd vdd pch w=1u "
              "l=30n`");
    // two lines: `Mu` is on no instance path
    EXPECT_EQ(rows[1].message,
              "2 lines, the first `MN1` in subckt `inv`: no NMOS or PMOS card `nch`, nor bins "
              "`nch.N`, on the instance path of the MOSFET (first at `xa.MN1`). Line: `MN1 y a "
              "vss vss nch w=1u l=30n`");
    EXPECT_EQ(rows[2].message,
              "`Du` in subckt `unused`: no D card `dx` on the instance path of the line (no "
              "instance path reaches it, so HSPICE does not check it). Line: `Du a 0 dx`");
    EXPECT_EQ(rows[5].message,
              "`R1` at the top level: no R card `rppoly`, nor a parameter of this name, on the "
              "instance path of the line. Line: `R1 1 0 rppoly w=1u l=10u`");
    const std::vector<DiagnosticRow> wrong = with_code(net, "wrong_model_type");
    ASSERT_EQ(levels_and_lines(wrong), (std::vector<Row>{{"error", 15}}));
    EXPECT_EQ(wrong[0].message,
              "`Q2` at the top level: the model `dcard` is of the type `d`, and the line needs "
              "one of the type NPN or PNP. Line: `Q2 1 2 0 dcard`");
}

// The names are missing also when a file could not be read
TEST(MissingModels, WithAMissingFile) {
    TempFolder folder;
    Net net = load_text(folder, "no_file",
                        "* t\n"
                        ".lib '/no/such/pdk.lib' tt\n"
                        "M1 1 2 0 0 nch w=1u l=30n\n"
                        "R1 1 0 rppoly w=1u l=10u\n"
                        "X1 1 2 nand\n"
                        ".lib '/no/such/pdk.lib' mc\n" // one file
                        ".include 'cells.inc'\n"
                        ".end\n");
    const std::vector<DiagnosticRow> rows = with_code(net, "unresolved_model");
    ASSERT_EQ(levels_and_lines(rows), (std::vector<Row>{{"error", 3}, {"error", 4}}));
    EXPECT_EQ(rows[1].message,
              "`R1` at the top level: no R card `rppoly`, nor a parameter of this name, on the "
              "instance path of the line; a file or a statement that could not be read can "
              "define it. Line: `R1 1 0 rppoly w=1u l=10u`");
    // what is missing, in numbers
    const Summary s = net.summary();
    EXPECT_EQ(s.missing_files, 2u);
    EXPECT_EQ(s.missing_subckts, 1u);
    EXPECT_EQ(s.missing_models, 2u);
    EXPECT_TRUE(contains(s.expanded_note, "3 lines name a file that cannot be read"))
        << s.expanded_note;
    EXPECT_TRUE(contains(s.expanded_note, "other errors, which do not change the counts "
                                          "(diagnostics `unresolved_model` 2)"))
        << s.expanded_note;
}

// An analysis line or a `.data` block with an error defines no card and no parameter: what is
// missing is missing
TEST(MissingModels, WithABadAnalysisLine) {
    TempFolder folder;
    Net net = load_text(folder, "bad_tran",
                        "* t\n"
                        "R1 1 0 rppoly w=1u l=10u\n"
                        "R2 1 0 'nosuch*2'\n"
                        "V1 1 0 1\n"
                        ".tran 1n\n"
                        ".subckt s a\n.op\nR1 a 0 1\n.ends\n"
                        ".data d a b\n1\n.enddata\n.data d a\n1\n.enddata\n");
    EXPECT_EQ(with_code(net, "undefined_param").size(), 1u);
    const std::vector<DiagnosticRow> rows = with_code(net, "unresolved_model");
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_FALSE(contains(rows[0].message, "can define it")) << rows[0].message;
}

// A card inside a subckt is visible on the instance paths through it only
TEST(MissingModels, ACardOnSomeOfThePaths) {
    TempFolder folder;
    const string cell = "* t\n"
                        ".subckt cell a\n"
                        "M1 a a 0 0 nch w=1u l=1u\n"
                        ".ends\n"
                        ".subckt wrap a\n"
                        ".model nch nmos level=1\n"
                        "x1 a cell\n"
                        ".ends\n"
                        "xw 1 wrap\n";
    EXPECT_TRUE(
        with_code(load_text(folder, "all", cell + "v1 1 0 1\n"), "unresolved_model").empty());
    const std::vector<DiagnosticRow> rows =
        with_code(load_text(folder, "some", cell + "xc 1 cell\nv1 1 0 1\n"), "unresolved_model");
    EXPECT_EQ(levels_and_lines(rows), (std::vector<Row>{{"error", 3}})) << shown(rows);
}

// The names of bins count, and an encrypted block can have the card
TEST(MissingModels, BinsAndEncryptedCards) {
    TempFolder folder;
    const string line = "* t\nM1 1 1 0 0 nch w=1u l=1u\nv1 1 0 1\n";
    EXPECT_TRUE(with_code(load_text(folder, "bins",
                                    line + ".model nch.1 nmos level=54 lmin=1n lmax=9u wmin=1n "
                                           "wmax=9u\n"),
                          "unresolved_model")
                    .empty());
    Net net = load_text(folder, "prot", line + ".prot freelib\nx1234\n.unprot\n");
    const std::vector<DiagnosticRow> rows = with_code(net, "unresolved_model");
    ASSERT_EQ(levels_and_lines(rows), (std::vector<Row>{{"warning", 2}})) << shown(rows);
    EXPECT_TRUE(contains(rows[0].message, "encrypted text, which is not read, can define it"))
        << rows[0].message;
}
