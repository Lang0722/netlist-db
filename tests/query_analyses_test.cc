// The query `analyses`, and what the other answers say about the analysis lines: the
// diagnostics of their numbers, the counts of the summary, and the caveats of a value that a
// sweep changes. The rules are those of the circuit (analysis_plan_test.cc).
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "query_kit.h"

using namespace query_kit;
using std::string;

namespace {

constexpr const char* kDeck = "* the analyses\n"
                              ".param w=1u l=2 vmax=2\n"
                              "v1 a 0 1\n"
                              ".subckt cell p\nv2 p 0 1\nr1 p 0 'w*1e6'\n.ends\n"
                              "x1 b cell\n"
                              ".temp 25 125\n"
                              ".op 1n\n"
                              ".dc v1 0 vmax 0.5 x1.v2 poi 2 1 3\n"
                              ".data d1 w l\n1u 2\n3u 4\n.enddata\n"
                              ".ac dec 10 1k 1meg sweep data=d1\n"
                              ".tran 1n 10n 2n 20n start=5n uic sweep temp 25 75 50\n"
                              ".end\n";

// The caveats of the parameter `name` of the element `path`, one a line
string caveats_of(const Net& net, const string& path, const string& name) {
    for (const Resolved& param : net.resolve_element(path).get().params) {
        if (param.name != name) continue;
        string all;
        for (const string& caveat : param.caveats) all += caveat + "\n";
        return all;
    }
    return "no parameter `" + name + "`";
}

} // namespace

TEST(QueryAnalyses, EachLineWithItsPoints) {
    TempFolder folder;
    const string answer = to_json(load_text(folder, "deck", kDeck).analyses().get());
    const char* const parts[] = {
        "{\"temperatures\":[2.5e1,1.25e2],\"analyses\":{\"items\":[{\"kind\":\"op\",",
        "\"times\":[1e-9]",
        "\"text\":\".dc v1 0 vmax 0.5 x1.v2 poi 2 1 3\"",
        "\"line\":11}",
        "\"loops\":[{\"kind\":\"step\",\"changes\":[{\"kind\":\"source\",\"name\":\"v1\"}],"
        "\"points\":5,\"first\":[0e0],\"last\":[2e0]},"
        "{\"kind\":\"poi\",\"changes\":[{\"kind\":\"source\",\"name\":\"x1.v2\"}],"
        "\"points\":2,\"first\":[1e0],\"last\":[3e0],\"rows\":[[1e0],[3e0]]}]",
        "{\"kind\":\"dec\",\"changes\":[{\"kind\":\"frequency\",\"name\":\"\"}],"
        "\"points\":31,\"first\":[1e3],\"last\":[1e6]}",
        "{\"kind\":\"data\",\"changes\":[{\"kind\":\"parameter\",\"name\":\"w\"},"
        "{\"kind\":\"parameter\",\"name\":\"l\"}],\"points\":2,\"first\":[1e-6,2e0],"
        "\"last\":[3e-6,4e0],\"rows\":[[1e-6,2e0],[3e-6,4e0]],\"block\":{\"name\":\"d1\",",
        "\"line\":12}",
        "\"intervals\":[{\"step\":1e-9,\"stop\":1e-8},{\"step\":2e-9,\"stop\":2e-8}],"
        "\"start\":5e-9,\"uic\":true",
        "\"total\":4,\"next_cursor\":null},\"caveats\":[]}",
    };
    for (const char* part : parts) EXPECT_TRUE(contains(answer, part)) << part << "\n" << answer;
}

// The text of a line with `+` lines is the whole statement, without its comments
TEST(QueryAnalyses, ALineWithPlusLines) {
    TempFolder folder;
    const Net net = load_text(folder, "deck",
                              "* t\nv1 a 0 1\nr1 a 0 1\n.DC v1 0 1\n+ 0.5 $ the step\n"
                              "* a comment\n+ sweep temp poi 2\n+ 25 75\n.op\n.end\n");
    const std::vector<AnalysisRow> rows = net.analyses().get().analyses.items;
    ASSERT_EQ(rows.size(), 2u);
    EXPECT_EQ(rows[0].text, ".DC v1 0 1 0.5 sweep temp poi 2 25 75");
    EXPECT_EQ(rows[1].text, ".op");
}

TEST(QueryAnalyses, Pages) {
    TempFolder folder;
    const Net net = load_text(folder, "deck", kDeck);
    const Analyses first = net.analyses(page_of_size(3)).get();
    EXPECT_EQ(first.analyses.total, 4u);
    EXPECT_EQ(first.analyses.items.size(), 3u);
    const Analyses second = net.analyses(page_after(3, first.analyses.next_cursor)).get();
    ASSERT_EQ(second.analyses.items.size(), 1u);
    EXPECT_EQ(second.analyses.items[0].kind, "tran");
    EXPECT_TRUE(net.analyses(page_after(3, "x")).failed_with(QueryError::Kind::BadArgument));
}

// A line that HSPICE rejects is no analysis: it is a diagnostic, and the answer says so.
TEST(QueryAnalyses, ALineWithAnError) {
    TempFolder folder;
    const Net net = load_text(folder, "deck",
                              "* t\nv1 a 0 1\nr1 a 0 1\n.dc v1 0 1 0\n.tran 1n 9n 2n\n.op\n"
                              ".alter\n.ac lin 1 1k 1k\n.end\n");
    const Analyses answer = net.analyses().get();
    EXPECT_EQ(answer.analyses.total, 2u);
    ASSERT_EQ(answer.caveats.size(), 3u);
    EXPECT_EQ(answer.caveats[0], "`.dc v1 0 1 0`: the step is 0");
    EXPECT_TRUE(contains(answer.caveats[1], "`.tran 1n 9n 2n`: HSPICE takes the third number"))
        << answer.caveats[1];
    EXPECT_TRUE(contains(answer.caveats[2], ".alter #1")) << answer.caveats[2];
    std::vector<DiagnosticRow> rows;
    for (const DiagnosticRow& row : diagnostics_of(net)) {
        if (row.code == "analysis_values") rows.push_back(row);
    }
    ASSERT_EQ(rows.size(), 2u);
    EXPECT_EQ(rows[0].level, "error");
    EXPECT_EQ(rows[0].message, "`.dc v1 0 1 0`: the step is 0");
    EXPECT_EQ(rows[0].loc.line, 4u);
    EXPECT_EQ(rows[1].level, "warning");
    EXPECT_EQ(rows[1].loc.line, 5u);
}

// `{...}` is an error of the parse: the numbers of the line add no second one
TEST(QueryAnalyses, AnErrorOfTheParseIsGivenOnce) {
    TempFolder folder;
    const Net net = load_text(folder, "deck", "* t\nv1 a 0 1\nr1 a 0 1\n.tran {t} 3n\n.end\n");
    std::vector<string> codes;
    for (const DiagnosticRow& row : diagnostics_of(net)) {
        if (row.level == "error") codes.push_back(row.code);
    }
    EXPECT_EQ(codes, std::vector<string>{"braces"});
    EXPECT_EQ(net.analyses().get().caveats.size(), 1u);
}

TEST(QueryAnalyses, TheSummaryCountsThem) {
    TempFolder folder;
    const string answer = to_json(load_text(folder, "deck", kDeck).summary());
    const char* const counts = "\"analyses\":{\"ac\":1,\"dc\":1,\"op\":1,\"tran\":1}";
    EXPECT_TRUE(contains(answer, counts)) << answer;
}

// The value of the deck is the one of the `.op`. A sweep gives a caveat to what it changes, and
// to nothing else.
TEST(QueryAnalyses, TheCaveatsOfWhatASweepChanges) {
    TempFolder folder;
    const Net net = load_text(folder, "deck",
                              "* t\n.param p=1\nv1 a 0 1\nv3 a 0 1\n"
                              ".subckt cell p\nv2 p 0 1\nr1 p 0 w\n.ends\n"
                              ".subckt top p w=5\nx2 p cell\n.ends\n"
                              "x1 b top\nx3 c top\n"
                              ".dc x1.x2.v2 0 1 0.5 data=d1\n"
                              ".data d1 v1 w\n1 2\n.enddata\n"
                              ".if (p > 1)\n.dc v3 0 1 1\n.endif\n.end\n");
    // the source of one instance, not the one of another
    EXPECT_TRUE(contains(caveats_of(net, "x1.x2.v2", "dc"), "`x1.x2.v2` is swept by .dc"));
    EXPECT_EQ(caveats_of(net, "x3.x2.v2", "dc"), "");
    // a column of a `.data` block is a parameter, and never a source (dc_data)
    EXPECT_EQ(caveats_of(net, "v1", "dc"), "");
    // with `parhier=global` the sweep of `w` hides the `w` of a subckt (dc_local_param)
    const string w = caveats_of(net, "x1.x2.r1", "r");
    EXPECT_TRUE(contains(w, "`w` is swept by .dc")) << w;
    EXPECT_TRUE(contains(w, "`.data` block `d1`")) << w;
    // a line in a branch that is not taken runs nothing
    EXPECT_EQ(caveats_of(net, "v3", "dc"), "");
}
