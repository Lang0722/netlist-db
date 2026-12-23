// A DSPF read as a stream: the answers that read its blocks again, and a
// file that changed since the load.
#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "query_kit.h"

using namespace query_kit;
using std::string;

namespace {

const char* const kMain = "* t\n.include 'inv.dspf'\n.model nch nmos level=1\n.model pch pmos "
                          "level=1\nxi in out vdd 0 inv\nvdd vdd 0 1\nvin in 0 0.5\n.end\n";

string inv_dspf() { return read_file(repo("golden/cases/dspf_backannot/inv.dspf")); }

} // namespace

TEST(DspfStream, ParasiticLinesReadAgain) {
    TempFolder folder;
    Net net =
        load(write_deck(folder, "stream_again", {{"main.sp", kMain}, {"inv.dspf", inv_dspf()}}));
    // a parasitic element: its line, read from the file
    const ElementInfo r2 = net.element_info("xi.r2").get();
    EXPECT_EQ(r2.kind, "resistor");
    EXPECT_EQ(r2.loc.line, 14u);
    EXPECT_TRUE(ends_with(r2.loc.file, "inv.dspf")) << r2.loc.file;
    std::vector<string> nets;
    for (const PinNet& p : r2.pins)
        nets.push_back(p.net);
    EXPECT_EQ(nets, (std::vector<string>{"A:1", "MN1:G"}));
    const ElementParams v = net.resolve_element("xi.r2").get();
    ASSERT_FALSE(v.params.empty());
    EXPECT_EQ(value_of(v.params[0]), 5.0);
    // the text of the definition is the file's, with its parasitic lines
    const SubcktText text = net.subckt_text("inv", all_page()).get();
    const std::vector<string>& lines = text.lines.items;
    EXPECT_NE(std::find(lines.begin(), lines.end(), "R2 A:1 MN1:G 5"), lines.end());
    EXPECT_EQ(text.first_line, 7u);
    // the diagnostics name the lines of the file
    EXPECT_EQ(net.net_info("xi", "A", NetView::Physical, all_page()).get().total, 10u);
}

// The parser gets the DSPF without its parasitic lines, so its line numbers are
// not those of the file. The note about the text names the line of the file only.
TEST(DspfStream, ANoteAboutTheTextIsAtItsLine) {
    TempFolder folder;
    string dspf = inv_dspf();
    const std::size_t ends = dspf.find("\n.ENDS");
    ASSERT_NE(ends, string::npos);
    dspf.insert(ends + 1, "* one\r* two \xE9\n");
    const std::uint32_t line =
        1 + static_cast<std::uint32_t>(std::count(dspf.begin(), dspf.begin() + ends + 1, '\n'));
    Net net = load(write_deck(folder, "stream_notes", {{"main.sp", kMain}, {"inv.dspf", dspf}}));
    const std::vector<DiagnosticRow> warnings = diags_of_level(net, DiagLevel::Warning);
    const std::vector<DiagnosticRow> lone_cr = of_code(warnings, "lone_cr");
    ASSERT_EQ(lone_cr.size(), 1u);
    EXPECT_EQ(lone_cr[0].loc.line, line);
    EXPECT_TRUE(contains(lone_cr[0].message, "(the first one ends this line)"))
        << lone_cr[0].message;
    const std::vector<DiagnosticRow> encoding = of_code(warnings, "non_utf8");
    ASSERT_EQ(encoding.size(), 1u);
    EXPECT_EQ(encoding[0].loc.line, line + 1);
    EXPECT_TRUE(contains(encoding[0].message, "(the first one is on this line)"))
        << encoding[0].message;
}

// Also when the first `;` comment is on a parasitic line
TEST(DspfStream, SemicolonCommentsAreOneError) {
    TempFolder folder;
    string dspf = inv_dspf();
    const string line = "R2 A:1 MN1:G 5";
    const std::size_t at = dspf.find(line);
    ASSERT_NE(at, string::npos);
    dspf.insert(at + line.size(), " ; five");
    Net net = load(write_deck(folder, "stream_semi", {{"main.sp", kMain}, {"inv.dspf", dspf}}));
    const std::vector<DiagnosticRow> errors = diags_of_level(net, DiagLevel::Error);
    ASSERT_EQ(errors.size(), 1u);
    EXPECT_EQ(errors[0].code, "semicolon_comment");
    EXPECT_EQ(errors[0].loc.line, 14u);
    const ElementParams r2 = net.resolve_element("xi.r2").get();
    ASSERT_FALSE(r2.params.empty());
    EXPECT_EQ(value_of(r2.params[0]), 5.0);
}

TEST(DspfStream, ChangedSinceTheLoad) {
    TempFolder folder;
    const string main =
        write_deck(folder, "stream_changed", {{"main.sp", kMain}, {"inv.dspf", inv_dspf()}});
    Net net = load(main);
    // the answers read the file at their first question: the physical view
    // reads its lines before the edit
    NetInfo a = net.net_info("xi", "A", NetView::Logical, all_page()).get();
    EXPECT_TRUE(a.has_parasitics);
    EXPECT_EQ(a.parasitics.r_count, 3u);
    net.net_info("xi", "A", NetView::Physical, all_page()).get();
    net.element_info("xi").get();
    folder.write("stream_changed/inv.dspf", inv_dspf() + "* edited\n");
    // what the first read kept still answers
    a = net.net_info("xi", "A", NetView::Logical, all_page()).get();
    EXPECT_TRUE(a.has_parasitics);
    EXPECT_EQ(a.parasitics.r_count, 3u);
    // the lines read before the edit answer no more
    const QueryError err = net.net_info("xi", "A", NetView::Physical, all_page()).err();
    EXPECT_EQ(err.kind, QueryError::Kind::SourceChanged);
    EXPECT_TRUE(contains(err.message, "changed since the load")) << err.message;
    EXPECT_TRUE(net.element_info("xi.r1").failed_with(QueryError::Kind::SourceChanged));
    // a file that is gone
    std::filesystem::remove(folder.file("stream_changed/inv.dspf"));
    EXPECT_TRUE(net.subckt_text("inv", all_page()).failed_with(QueryError::Kind::SourceChanged));
}

// A `.option sim_dspf` file that fails in the middle of its read (here, a
// run of lines that `\` joins with no end in 64 MiB) is a read error, with
// its reason, not a file that is missing.
TEST(DspfStream, ReadFailedIsNotMissing) {
    const string pre = "* t\n.option sim_dspf=\"inv inv.dspf\"\n.subckt inv A Y VDD VSS\nMN1 Y A "
                       "VSS VSS nch\n.ends\nxi in out vdd 0 inv\n.end\n";
    const string line = "* " + string(1000, 'x') + " \\\n";
    const string tail = repeated(line, (std::size_t{72} << 20) / line.size());
    TempFolder folder;
    Net net = load(write_deck(folder, "stream_read_failed",
                              {{"pre.sp", pre}, {"inv.dspf", inv_dspf() + tail}}));
    const std::vector<string> codes = codes_of(all_diags(net));
    auto has = [&](const char* code) {
        return std::find(codes.begin(), codes.end(), code) != codes.end();
    };
    EXPECT_TRUE(has("dspf_read_failed")) << joined(codes);
    EXPECT_FALSE(has("dspf_file_missing")) << joined(codes);
}
