// The rules of the query layer checked on small decks: the reading order of the
// lines through includes, the globs of a filter, and diagnostics that are given
// once.
#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "query/diagnostics.h"
#include "query/doc_order.h"
#include "query/session.h"
#include "query/suggest.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "test_kit.h"

using namespace spice;
using namespace spice::query;
using namespace test_kit;

namespace {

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
        repo("scripts/hspice_kit/dspf_hier/hier_missing_instance/deck.sp"),
        "dspf_path_instance_missing");
    ASSERT_EQ(missing.size(), 1u);
    EXPECT_NE(missing[0].message.find("HSPICE: \"netlist missing instance\""), std::string::npos);
}
