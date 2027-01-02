// The query `analyses`, and what the other answers say about the analysis lines, the output
// lines and the measures: the diagnostics of their numbers and names, the counts of the summary,
// and the caveats of a value that a sweep changes. The rules are those of the circuit
// (analysis_plan_test.cc, output_plan_test.cc).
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
        "\"total\":4,\"next_cursor\":null},\"outputs\":{\"items\":[],\"total\":0,"
        "\"next_cursor\":null},\"measures\":{\"items\":[],\"total\":0,\"next_cursor\":null},"
        "\"caveats\":[]}",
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

TEST(QueryAnalyses, OutputsAndMeasures) {
    TempFolder folder;
    const string answer = to_json(load_text(folder, "deck",
                                            "* t\n.param vdd=2\nv1 a 0 1\nr1 a b 1k\nr2 b 0 1k\n"
                                            ".tran 1n 9n\n"
                                            ".PRINT v(a) y=par('v(b)*vdd')\n+ $ and\n+ i(r1)\n"
                                            ".probe ac vdb(b)\n"
                                            ".meas tran M1 trig v(a) val='vdd/2' rise=1\n"
                                            "+ targ v(b)=0.5 fall=last\n"
                                            ".meas dc_cont m2 find i(r1) when v(b)='v(a)/vdd'\n"
                                            ".meas m3 param='m1*vdd'\n.end\n")
                                      .analyses()
                                      .get());
    const char* const parts[] = {
        "\"outputs\":{\"items\":[{\"command\":\"print\",\"analysis\":\"tran\","
        "\"variables\":[\"v(a)\",\"y=par('v(b)*2')\",\"i(r1)\"],\"loc\":{",
        "\"line\":7}},{\"command\":\"probe\",\"analysis\":\"ac\",\"variables\":[\"vdb(b)\"],",
        "\"total\":2,\"next_cursor\":null},\"measures\":{\"items\":[{\"result\":\"M1\","
        "\"analysis\":\"tran\",\"parts\":[{\"kind\":\"trig\",\"variables\":[\"v(a)\"],"
        "\"values\":{\"val\":1e0,\"rise\":1e0}},{\"kind\":\"targ\",\"variables\":[\"v(b)\"],"
        "\"values\":{\"val\":5e-1,\"fall\":-1e0}}],\"text\":\".meas tran M1 trig v(a) val='vdd/2' "
        "rise=1 targ v(b)=0.5 fall=last\",\"loc\":{",
        "{\"result\":\"m2\",\"analysis\":\"dc\",\"continuous\":true,\"parts\":[{\"kind\":\"find\","
        "\"variables\":[\"i(r1)\"],\"values\":{}},{\"kind\":\"when\",\"variables\":[\"v(b)\"],"
        "\"values\":{\"val\":\"v(a)/2\"}}],",
        "\"parts\":[{\"kind\":\"param\",\"variables\":[],\"values\":{\"param\":\"m1*2\"}}],",
        "\"total\":3,\"next_cursor\":null},\"caveats\":[]}",
    };
    for (const char* part : parts) EXPECT_TRUE(contains(answer, part)) << part << "\n" << answer;
}

// The three lists have the same page.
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

    const Net other = load_text(folder, "other",
                                "* t\nv1 a 0 1\nr1 a 0 1\n.tran 1n 9n\n.meas m1 max v(a)\n"
                                ".meas m2 min v(a)\n.meas m3 pp v(a)\n.print v(a)\n.end\n");
    const Analyses page = other.analyses(page_of_size(2)).get();
    EXPECT_EQ(page.analyses.items.size() + page.outputs.items.size(), 2u);
    EXPECT_EQ(page.measures.items.size(), 2u);
    EXPECT_FALSE(page.outputs.has_next);
    const Analyses rest = other.analyses(page_after(2, page.measures.next_cursor)).get();
    EXPECT_EQ(rest.analyses.items.size() + rest.outputs.items.size(), 0u);
    ASSERT_EQ(rest.measures.items.size(), 1u);
    EXPECT_EQ(rest.measures.items[0].result, "m3");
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

// What HSPICE leaves out of an output line or a measure, or stops at
TEST(QueryAnalyses, AnOutputWithAProblem) {
    TempFolder folder;
    const string text = "* t\nv1 a 0 1\nr1 a 0 1\n.tran 1n 9n\n.print v(a) v(nosuch)\n"
                        ".meas m1 max v(a) from=t1\n.meas m2 max par('nofun(a)')\n"
                        ".meas m3 when v(a)=1 rise=0\n";
    const Net net = load_text(folder, "deck", text + ".alter\n.meas m1 min v(a)\n.end\n");
    const auto rows_of = [](const Net& deck) {
        std::vector<string> rows;
        for (const DiagnosticRow& row : diagnostics_of(deck)) {
            if (row.code != "output_values") continue;
            rows.push_back(row.level + " " + std::to_string(row.loc.line) + ": " + row.message);
        }
        return rows;
    };
    const std::vector<string> rows = rows_of(net);
    ASSERT_EQ(rows.size(), 4u) << joined(rows, "\n");
    EXPECT_EQ(rows[0], "warning 5: `.print v(a) v(nosuch)`: the circuit has no node `nosuch`: "
                       "HSPICE leaves the output out");
    EXPECT_EQ(rows[1], "warning 6: `.meas m1 max v(a) from=t1`: undefined parameter `t1`: HSPICE "
                       "ignores the measure");
    EXPECT_EQ(rows[2], "error 7: `.meas m2 max par('nofun(a)')`: unknown function `nofun`");
    EXPECT_EQ(rows[3], "warning 8: `.meas m3 when v(a)=1 rise=0`: HSPICE takes `rise=1` for "
                       "`rise=0`");
    const Analyses answer = net.analyses().get();
    ASSERT_EQ(answer.outputs.items.size(), 1u);
    EXPECT_EQ(answer.outputs.items[0].variables, std::vector<string>{"v(a)"});
    ASSERT_EQ(answer.measures.items.size(), 1u);
    EXPECT_EQ(answer.measures.items[0].result, "m3");
    ASSERT_EQ(answer.caveats.size(), 5u) << joined(answer.caveats, "\n");
    EXPECT_TRUE(contains(answer.caveats[4], ".alter #1")) << answer.caveats[4];

    // A file that is missing can have the name, and the function
    const std::vector<string> hedged =
        rows_of(load_text(folder, "missing", text + ".inc 'nosuch.inc'\n"));
    ASSERT_EQ(hedged.size(), 4u) << joined(hedged, "\n");
    for (std::size_t k = 0; k < 3; ++k) {
        EXPECT_TRUE(contains(hedged[k], "; a file or a statement that could not be read can define "
                                        "it"))
            << hedged[k];
    }
    // The parasitic lines of a DSPF have more nodes and elements
    folder.write("dspf/n.dspf", "*|DSPF 1.5\n.subckt s a\n*|NET a 1f\n*|P (a X 0 0 0)\nR1 a a:1 1\n"
                                "C1 a:1 0 1f\n.ends\n");
    const std::vector<string> left = rows_of(load_text(folder, "dspf", text + ".inc 'n.dspf'\n"));
    EXPECT_EQ(left, (std::vector<string>{rows[2], rows[3]})) << joined(left, "\n");

    // With a subckt as the root, the lines still read the top level
    const Net sub = load_top(write_deck(folder, "sub",
                                        {{"main.sp", text + ".subckt s p\nr1 p 0 1\n"
                                                            ".ends\n.end\n"}}),
                             "s");
    EXPECT_EQ(rows_of(sub), rows);
}

// `{...}` is an error of the parse: the numbers of the line add no second one
TEST(QueryAnalyses, AnErrorOfTheParseIsGivenOnce) {
    TempFolder folder;
    const Net net = load_text(folder, "deck",
                              "* t\nv1 a 0 1\nr1 a 0 1\n.tran {t} 3n\n"
                              ".meas tran m max v(a) from={t}\n.end\n");
    std::vector<string> codes;
    for (const DiagnosticRow& row : diagnostics_of(net)) {
        if (row.level == "error") codes.push_back(row.code);
    }
    EXPECT_EQ(codes, (std::vector<string>{"braces", "braces"}));
    EXPECT_EQ(net.analyses().get().caveats.size(), 2u);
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
