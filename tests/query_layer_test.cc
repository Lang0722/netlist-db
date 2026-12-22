// The rules of the query layer checked on small decks: names that more than
// one line of a level has, a multiplier of zero or less, the reading order of
// the lines through includes, the globs of a filter, and diagnostics that are
// given once.
#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "query/diagnostics.h"
#include "query/doc_order.h"
#include "query/duplicates.h"
#include "query/multiplier.h"
#include "query/session.h"
#include "query/suggest.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "temp_folder.h"

using namespace spice;
using namespace spice::query;

namespace {

struct Built {
    Deck deck;
    Netlist netlist;
};

// The netlist of `text` (a title line is added), with the files `more`
// (name, text) beside it
std::unique_ptr<Built> build(const std::string& text,
                             const std::vector<std::pair<std::string, std::string>>& more = {}) {
    TempFolder folder;
    for (const auto& file : more)
        folder.write(file.first, file.second);
    auto built = std::make_unique<Built>();
    built->deck = parse_deck({folder.write("deck.sp", "* test\n" + text).string()});
    built->netlist = build_netlist(built->deck);
    return built;
}

// The diagnostics of the load of `path` with the code `code`
std::vector<Diag> diagnostics_of(const std::string& path, const std::string& code) {
    LoadOptions options;
    options.path = path;
    LoadError error;
    std::unique_ptr<Session> session = Session::load(options, error);
    EXPECT_NE(session, nullptr) << error.message;
    std::vector<Diag> found;
    if (session == nullptr) return found;
    for (const Diag& d : session->diagnostics()) {
        if (d.code == code) found.push_back(d);
    }
    return found;
}

} // namespace

// golden `elem_dup_name`: any letter case; the later line is named
TEST(DuplicateNames, LaterLineInAnyLetterCase) {
    auto b = build("r1 a b 1\nr2 a b 2\nR1 a b 3\n");
    std::vector<DuplicateName> dups = duplicate_names(b->netlist.top);
    ASSERT_EQ(dups.size(), 1u);
    EXPECT_EQ(dups[0].line->name(), "R1");
    EXPECT_EQ(dups[0].first->name(), "r1");
    EXPECT_FALSE(dups[0].in_branch);
}

// An instance reads one branch of a block: one name in two branches is no
// duplicate (golden/NOTES.md, the `.if` macro with `M0` in each branch); a
// name in a branch and outside the block is one, in a branch
TEST(DuplicateNames, BranchesOfOneBlockExcludeEachOther) {
    auto b = build(".param s=1\n.if (s)\nr1 a b 1\n.else\nr1 a b 2\n.endif\n");
    EXPECT_TRUE(duplicate_names(b->netlist.top).empty());
    b = build(".param s=1\nr1 a b 0\n.if (s)\nr2 a b 1\n.endif\nr2 a b 2\n.if (s)\nr1 a b 3\n"
              ".endif\n");
    std::vector<DuplicateName> dups = duplicate_names(b->netlist.top);
    ASSERT_EQ(dups.size(), 2u);
    EXPECT_EQ(dups[0].line->name_span().line, 7u);
    EXPECT_TRUE(dups[0].in_branch);
    EXPECT_EQ(dups[1].line->name_span().line, 9u);
    EXPECT_TRUE(dups[1].in_branch);
}

// golden `elem_m_zero`, `hier_m_zero`: a number of zero or less, also in
// quotes with a sign; an expression is not computed
TEST(Multiplier, NumberOfZeroOrLess) {
    auto b = build(".subckt c a\nr1 a 0 1\n.ends\n"
                   "x1 1 c m=0\nx2 1 c m='-1'\nr2 1 0 1 m=+0\nr3 1 0 1 m='1-1'\nr4 1 0 1 m=2\n"
                   "v1 1 0 1 m=0\n");
    std::vector<std::string> written;
    for (const ElementLine& line : b->netlist.top.elements) {
        std::string m;
        if (m_not_positive(line, m)) written.push_back(std::string(line.name()) + "=" + m);
    }
    EXPECT_EQ(written, (std::vector<std::string>{"x1=0", "x2=-1", "r2=+0"}));
}

// Of an `m=` written twice the last counts, as in the flat circuit and as
// for `r=` in HSPICE (golden `elem_dup_kw`; not probed for `m=`)
TEST(Multiplier, LastOneOfTheLine) {
    auto b = build("r1 1 0 1 m=0 m=2\nr2 1 0 1 m=2 m=0\nr3 1 0 1 m=0 M='1-1'\n");
    std::vector<std::string> written;
    for (const ElementLine& line : b->netlist.top.elements) {
        std::string m;
        if (m_not_positive(line, m)) written.push_back(std::string(line.name()) + "=" + m);
    }
    EXPECT_EQ(written, (std::vector<std::string>{"r2=0"}));
}

// An included file is read in place, at its include line
TEST(DocOrder, IncludedFileInPlace) {
    auto b = build("r1 a b 1\n.inc 'inc.sp'\nr2 a b 2\n", {{"inc.sp", "r3 a b 3\nr4 a b 4\n"}});
    const Deck& deck = b->deck;
    DocOrder order(deck);
    const SourceFile* main = deck.files[deck.top_files[0]].get();
    const SourceFile* inc = nullptr;
    for (const auto& file : deck.files) {
        if (file.get() != main) inc = file.get();
    }
    ASSERT_NE(inc, nullptr);
    EXPECT_LT(order.key(main, 2), order.key(inc, 1));
    EXPECT_LT(order.key(inc, 2), order.key(main, 4));
    EXPECT_LT(order.key(main, 4), order.key(nullptr, 0));
}

TEST(Suggest, Glob) {
    EXPECT_TRUE(glob_matches("in*", "inv"));
    EXPECT_TRUE(glob_matches("*", ""));
    EXPECT_TRUE(glob_matches("?nv", "inv"));
    EXPECT_TRUE(glob_matches("*a*b", "xaxxb"));
    EXPECT_FALSE(glob_matches("n*", "inv"));
    EXPECT_FALSE(glob_matches("inv?", "inv"));
    EXPECT_TRUE(glob_matches("IN*X", "inv_x"));
    // a `*` of the text is a character like the others
    EXPECT_TRUE(glob_matches("a*c", "a*bc"));
}

// A chain of includes past the limit of the parser is one diagnostic
TEST(Diagnostics, IncludeChainPastTheLimitOnce) {
    TempFolder folder;
    const std::size_t count = kMaxIncludeDepth + 10;
    for (std::size_t k = 0; k < count; ++k) {
        folder.write("f" + std::to_string(k) + ".sp", "R" + std::to_string(k) + " a b 1\n.inc 'f" +
                                                          std::to_string(k + 1) + ".sp'\n");
    }
    folder.write("f" + std::to_string(count) + ".sp", "R a b 1\n");
    const std::string top = folder.write("deck.sp", "* t\n.inc 'f0.sp'\n").string();
    EXPECT_EQ(diagnostics_of(top, "include_limit").size(), 1u);
}

// The error of a line of a file that is included twice is given once
TEST(Diagnostics, FileIncludedTwiceGivesItsErrorOnce) {
    TempFolder folder;
    folder.write("a.sp", "R1 a b 1\nR2 a b\n");
    const std::string top = folder.write("deck.sp", "* t\n.inc 'a.sp'\n.inc 'a.sp'\n").string();
    EXPECT_EQ(diagnostics_of(top, "no_value").size(), 1u);
}

// Two `.model` cards of one name in one scope, in any letter case; other
// scopes and the `.alter` blocks do not count (golden `inc_twice_params`)
TEST(Diagnostics, DuplicateModel) {
    TempFolder folder;
    const std::string top =
        folder
            .write("deck.sp", "* t\n.model m r\n.model M r\n.subckt s a\n.model m r\n.ends\n"
                              "R1 a b 1\n.alter\n.model m r\n")
            .string();
    const std::vector<Diag> dups = diagnostics_of(top, "duplicate_model");
    ASSERT_EQ(dups.size(), 1u);
    EXPECT_EQ(dups[0].level, DiagLevel::Error);
    EXPECT_EQ(dups[0].loc.line, 3u);
}

// The names of a back-annotated DSPF that miss the netlist: one diagnostic
// for each reason, at the file (kit `dspf_hier`)
TEST(Diagnostics, DspfNamesThatMissOncePerReason) {
    const std::vector<Diag> missing = diagnostics_of(
        std::string(SPICE_REPO_DIR) + "/scripts/hspice_kit/dspf_hier/hier_missing_instance/deck.sp",
        "dspf_path_instance_missing");
    ASSERT_EQ(missing.size(), 1u);
    EXPECT_NE(missing[0].message.find("HSPICE: \"netlist missing instance\""), std::string::npos);
}
