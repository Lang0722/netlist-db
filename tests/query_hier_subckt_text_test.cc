// `subckt_text`: the text of a definition as written, with its line numbers,
// in `.lib` sections and included files, paged.
#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "query_hier.h"

using namespace query_hier;
using std::string;
using Names = std::vector<string>;

namespace {

// The whole text of subckt `name`: its first line number, its lines and its
// caveats
struct WholeText {
    std::uint32_t line = 0;
    Names lines;
    Names caveats;
};

WholeText text_of(const Net& net, const string& name) {
    const SubcktText t = net.subckt_text(name, all_page()).get();
    EXPECT_EQ(t.lines.total, t.lines.items.size()) << name;
    EXPECT_EQ(t.first_line, t.loc.line) << name;
    return {t.first_line, t.lines.items, t.caveats};
}

} // namespace

TEST(HierSubcktText, SubcktTextIsTheTextAsWritten) {
    TempFolder folder;
    Net net = load_text(folder, "subckt_text_written",
                        "* title\r\n.param p=1\r\n* a comment before\r\n"
                        ".SUBCKT Inv a b wn=1u   $ header\r\n+ wp=2u\r\nr1 a b 1k\r\n"
                        "* body comment\r\n.ENDS Inv $ end comment\r\n\r\nx1 1 0 inv\r\n.end\r\n");
    const SubcktText t = net.subckt_text("INV", all_page()).get();
    EXPECT_EQ(t.name, net.subckt_info("inv", all_page()).get().name);
    EXPECT_TRUE(ends_with(t.loc.file, "main.sp")) << t.loc.file;
    const WholeText whole = text_of(net, "inv");
    EXPECT_EQ(whole.line, 4u);
    EXPECT_EQ(whole.lines, (Names{
                               ".SUBCKT Inv a b wn=1u   $ header",
                               "+ wp=2u",
                               "r1 a b 1k",
                               "* body comment",
                               ".ENDS Inv $ end comment",
                           }));
    EXPECT_TRUE(whole.caveats.empty()) << joined(whole.caveats);
}

TEST(HierSubcktText, SubcktTextNestedAndPaged) {
    Net net = load(deck_path("nested_def"));
    const WholeText cell = text_of(net, "outer>cell");
    EXPECT_EQ(cell.line, 6u);
    EXPECT_EQ(cell.lines, (Names{".subckt cell a b", "rc a b 2", ".ends"}));
    const WholeText outer = text_of(net, "outer");
    EXPECT_EQ(outer.line, 5u);
    ASSERT_EQ(outer.lines.size(), 10u);
    EXPECT_EQ(outer.lines[0], ".subckt outer a b");
    EXPECT_EQ(outer.lines[9], ".ends");
    // the nested definitions are part of the text
    EXPECT_EQ(outer.lines[1], ".subckt cell a b");
    const SubcktText p1 = net.subckt_text("outer", page_of_size(4)).get();
    EXPECT_EQ(p1.first_line, 5u);
    EXPECT_EQ(p1.lines.items.size(), 4u);
    EXPECT_EQ(opt(p1.lines.has_next, p1.lines.next_cursor), "4");
    const SubcktText p3 = net.subckt_text("outer", page_after(4, "8")).get();
    EXPECT_EQ(p3.first_line, 13u);
    EXPECT_EQ(p3.lines.items, (Names{"xd a b deep", ".ends"}));
    EXPECT_FALSE(p3.lines.has_next);
    EXPECT_EQ(p3.loc.line, 5u);
}

TEST(HierSubcktText, SubcktTextMacroEom) {
    Net net = load(deck_path("macro_eom"));
    const WholeText inv = text_of(net, "inv");
    EXPECT_EQ(inv.line, 2u);
    EXPECT_EQ(inv.lines, (Names{".macro inv a b rv=3", "r1 a b rv", ".eom"}));
    EXPECT_TRUE(inv.caveats.empty());
}

TEST(HierSubcktText, SubcktTextWithoutEnds) {
    TempFolder folder;
    Net net = load_text(
        folder, "subckt_text_no_ends",
        "* title\n.subckt open a b\nr1 a b 1\n* trailing comment\n\n   \n.end\nafter the end\n");
    WholeText open = text_of(net, "open");
    EXPECT_EQ(open.line, 2u);
    EXPECT_EQ(open.lines, (Names{".subckt open a b", "r1 a b 1", "* trailing comment"}));
    EXPECT_TRUE(any_holds(open.caveats, "missing_ends")) << joined(open.caveats);
    // no `.end` either: the text goes to the end of the file
    net = load_text(folder, "subckt_text_eof", "* title\n.subckt open a b\nr1 a b 1\n\n");
    open = text_of(net, "open");
    EXPECT_EQ(open.lines, (Names{".subckt open a b", "r1 a b 1"}));
    EXPECT_EQ(open.caveats.size(), 1u);
}

TEST(HierSubcktText, SubcktTextIncludeLines) {
    Net net = load(deck_path("include_in_subckt"));
    const WholeText holder = text_of(net, "holder");
    EXPECT_EQ(holder.lines,
              (Names{".subckt holder a b pv=3", ".include 'inc.sp'", "r0 a b 1", ".ends"}));
    ASSERT_EQ(holder.caveats.size(), 1u);
    EXPECT_TRUE(contains(holder.caveats[0], "1 `.include` or `.lib` line:")) << holder.caveats[0];
}

TEST(HierSubcktText, SubcktTextInALibSection) {
    TempFolder folder;
    const string deck = write_deck(
        folder, "subckt_text_lib",
        {{"main.sp", "* title\n.lib 'lib.sp' tt\nx1 1 0 cell\n.end\n"},
         {"lib.sp", "* cells\n.lib ff\n.subckt cell a b\nr1 a b 2\n.ends\n.endl ff\n.lib tt\n"
                    ".subckt cell a b\nr1 a b 1\n.ends cell\n.endl tt\n"}});
    Net net = load(deck);
    const SubcktText t = net.subckt_text("cell", all_page()).get();
    EXPECT_TRUE(ends_with(t.loc.file, "lib.sp")) << t.loc.file;
    EXPECT_EQ(t.first_line, 8u);
    EXPECT_EQ(t.lines.items, (Names{".subckt cell a b", "r1 a b 1", ".ends cell"}));
}

TEST(HierSubcktText, SubcktTextNotFound) {
    Net net = load(deck_path("hier_counts"));
    const Reply<SubcktText> lef = net.subckt_text("lef", all_page());
    ASSERT_TRUE(lef.failed_with(QueryError::Kind::NotFound)) << lef.error.message;
    const Names& near = lef.error.suggestions;
    EXPECT_TRUE(std::find(near.begin(), near.end(), "leaf") != near.end()) << joined(near);
    EXPECT_TRUE(
        net.subckt_text("leaf", page_after(5, "x")).failed_with(QueryError::Kind::BadArgument));
}

TEST(HierSubcktText, LibSectionLinesAfterBlankLines) {
    // blank and space-only lines before `.lib tt` counted in the line numbers
    TempFolder folder;
    const string deck = write_deck(
        folder, "lib_blank_lines",
        {{"main.sp", "* top\n.lib 'lib.l' tt\nx1 a b res\n.end\n"},
         {"lib.l",
          "* lib file\n\n   \n\t\n.lib tt\n.subckt res a b\nr1 a b 1k\n.ends res\n.endl tt\n"}});
    Net net = load(deck);
    const SubcktText t = net.subckt_text("res", all_page()).get();
    EXPECT_EQ(t.loc.line, 6u);
    EXPECT_EQ(t.first_line, 6u);
    EXPECT_EQ(t.lines.items, (Names{".subckt res a b", "r1 a b 1k", ".ends res"}));
    EXPECT_EQ(net.element_info("x1.r1").get().loc.line, 7u);
}

TEST(HierSubcktText, SubcktTextEndsWithContinuationLines) {
    TempFolder folder;
    Net net =
        load_text(folder, "ends_plus",
                  "* t\n.subckt buf a y\nr1 a y 1k\n.ends\n+ buf\n* after\nx2 1 2 buf\n.end\n");
    const SubcktText t = net.subckt_text("buf", all_page()).get();
    EXPECT_EQ(t.lines.items, (Names{".subckt buf a y", "r1 a y 1k", ".ends", "+ buf"}));
}

TEST(HierSubcktText, SubcktTextOfADuplicateDefinition) {
    Net net = load(deck_path("dup_subckt"));
    const SubcktText t = net.subckt_text("inv", all_page()).get();
    EXPECT_TRUE(any_holds(t.caveats, "is defined more than once")) << joined(t.caveats);
    EXPECT_EQ(t.caveats, net.subckt_info("inv", all_page()).get().caveats);
}

TEST(HierSubcktText, SubcktTextCursorPastTheEnd) {
    // an empty page after the last line
    Net net = load(deck_path("hier_counts"));
    const SubcktText all = net.subckt_text("leaf", all_page()).get();
    for (const char* cursor : {"100", "3000000000", "18446744073709551615"}) {
        const SubcktText t = net.subckt_text("leaf", page_after(5, cursor)).get();
        EXPECT_TRUE(t.lines.items.empty()) << cursor;
        EXPECT_EQ(t.lines.total, all.lines.total) << cursor;
        EXPECT_FALSE(t.lines.has_next) << cursor;
        EXPECT_EQ(t.first_line, all.first_line + all.lines.total) << cursor;
    }
}
