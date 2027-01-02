// The cost of the instance paths: deep ones, those with many readings
// (instance names with a `.`), and large top levels.
#include <gtest/gtest.h>

#include <chrono>
#include <string>
#include <vector>

#include "query_hier.h"
#include "time_limit.h"

using namespace query_hier;
using std::string;
using std::to_string;
using Clock = std::chrono::steady_clock;

namespace {

std::chrono::milliseconds time_since(Clock::time_point start) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start);
}

// A chain of lookup scopes: `s0` .. `s{n+2}` each nest a `z` that they do
// not call (so each is a lookup scope, as the unused `u` calls `z`) and call
// the next two with `xa` and `xa.xa`
string scoped_chain(std::size_t n) {
    string text = "* t\n.subckt z p\nrz p 0 1\n.ends\n.subckt u p\nxq p z\n.ends\n";
    for (std::size_t i = 0; i <= n + 2; ++i) {
        text += ".subckt s" + to_string(i) + " p\n.subckt z p\nrz p 0 2\n.ends\n";
        if (i < n + 2) text += "xa p s" + to_string(i + 1) + "\n";
        if (i + 2 <= n + 2) text += "xa.xa p s" + to_string(i + 2) + "\n";
        text += "r1 p 0 1\n.ends\n";
    }
    return text + "x0 1 s0\nxu 1 u\n";
}

// Pairs of lookup scopes: `p{i}` calls `d{i+1}` with `xa` and `p{i+1}` with
// `xa.xb`; `d{i}` nests a `q` (a lookup scope, as the unused `spare` calls
// `q`) and calls `p{i}` with `xb`
string scoped_pairs(std::size_t n) {
    string text = "* t\n.subckt q n\nrq n 0 1\n.ends\n.subckt spare n\nxs n q\n.ends\n";
    for (std::size_t i = 1; i <= n + 1; ++i) {
        const string s = to_string(i);
        text += ".subckt p" + s + " n\n";
        if (i <= n) text += "xa n d" + to_string(i + 1) + "\nxa.xb n p" + to_string(i + 1) + "\n";
        text += "r1 n 0 1\n.ends\n.subckt d" + s +
                " n\n.subckt q n\nrq n 0 2\n.ends\nrq n 0 1\nxb n p" + s + "\n.ends\n";
    }
    return text + "xa 1 d1\nxa.xb 1 p1\n";
}

// `part` `count` times, joined by `.`
string dotted(const string& part, std::size_t count) { return chain_of(part, count, "."); }

} // namespace

TEST(HierWalkCost, APathGoesAsDeepAsTheCircuit) {
    // each `s_i` nests `q` and calls it, then calls `s_{i+1}`
    const std::size_t n = 300;
    string text = "* t\n";
    for (std::size_t i = 0; i < n; ++i) {
        text += ".subckt s" + to_string(i) + " a\n.subckt q a\nrq a 0 1\n.ends\nxq a q\nx1 a s" +
                to_string(i + 1) + "\n.ends\n";
    }
    text += ".subckt s" + to_string(n) + " a\nr1 a 0 1\n.ends\nx0 1 s0\n";
    TempFolder folder;
    Net net = load_text(folder, "deep_chain", text);
    // `x0` and 254 `x1`, then `xq`: 256 levels of instances
    EXPECT_EQ(info(net, "x0" + repeated(".x1", 254) + ".xq.rq").def, "s254>q");
    const Reply<ElementInfo> below = net.element_info("x0" + repeated(".x1", 256) + ".xq");
    EXPECT_TRUE(below.failed_with(QueryError::Kind::BadArgument)) << below.error.message;
    EXPECT_TRUE(contains(below.error.message, "below 256 levels")) << below.error.message;
}

TEST(HierWalkCost, ElementLookupUsesANameIndex) {
    // a top level with 100k elements: each query looks up the names of the
    // path, not every element
    const std::size_t n = 100000;
    string text = "* t\n.subckt cell a\nrc a 0 1\n.ends\n";
    for (std::size_t k = 0; k < n; ++k)
        text += "r" + to_string(k) + " a" + to_string(k) + " 0 1\n";
    text += "x1 1 cell\n";
    TempFolder folder;
    Net net = load_text(folder, "name_index", text);
    // the first query builds the index of the top level
    EXPECT_EQ(info(net, "x1.rc").def, "cell");
    const Clock::time_point start = Clock::now();
    for (std::size_t k = 0; k < 2000; ++k) {
        EXPECT_EQ(info(net, "r" + to_string(k * 37 % n)).kind, "resistor");
        EXPECT_EQ(info(net, "x1.rc").def, "cell");
    }
    // a scan of the 100k elements for each of the 4000 queries takes seconds
    // even in release
    const auto took = time_since(start);
    EXPECT_LT(took, time_limit(1500ms)) << took.count() << " ms";
}

TEST(HierWalkCost, APathWithTooManyReadings) {
    // instance names with a `.` give a path many readings: some thousand are
    // read, and more than 65536 instances are refused at once
    TempFolder folder;
    Net net = load_text(folder, "scoped_chain", scoped_chain(60));
    EXPECT_TRUE(problems(net).empty()) << shown(problems(net));
    EXPECT_EQ(info(net, "x0." + repeated("xa.", 16) + "r1").def, "s16");
    const auto refused = [&](const string& path) {
        const Clock::time_point start = Clock::now();
        const Reply<ElementInfo> got = net.element_info(path);
        const auto took = time_since(start);
        EXPECT_TRUE(got.failed_with(QueryError::Kind::BadArgument)) << got.error.message;
        EXPECT_TRUE(contains(got.error.message, "too many readings")) << got.error.message;
        EXPECT_LT(took, time_limit(2s)) << took.count() << " ms";
    };
    refused("x0." + repeated("xa.", 60) + "r1");

    net = load_text(folder, "scoped_pairs", scoped_pairs(60));
    EXPECT_TRUE(problems(net).empty()) << shown(problems(net));
    EXPECT_EQ(info(net, dotted("xa.xb", 12) + ".r1").def, "p12");
    refused(dotted("xa.xb", 60) + ".r1");
}

TEST(HierWalkCost, ManyCallCycles) {
    // one diagnostic for each, with the first path to it
    const std::size_t n = 2000;
    string text = "* t\n";
    for (std::size_t k = 0; k < n; ++k) {
        const string s = to_string(k);
        text += ".subckt a" + s + " p\nxb p b" + s + "\n.ends\n.subckt b" + s + " p\nxa p a" + s +
                "\n.ends\nx" + s + " 1 a" + s + "\n";
    }
    TempFolder folder;
    const Net net = load_text(folder, "cycles", text);
    const Clock::time_point start = Clock::now();
    const std::vector<DiagnosticRow> cycles = with_code(net, "subckt_cycle");
    const auto took = time_since(start);
    EXPECT_LT(took, time_limit(1s)) << took.count() << " ms";
    ASSERT_EQ(cycles.size(), n);
    EXPECT_TRUE(contains(cycles[7].message, "(first at `x7.xb.xa`)"))
        << cycles[7].message;
}

TEST(HierWalkCost, APathStopsAtACallCycle) {
    TempFolder folder;
    // each level has `xa` and `xa.xa`, both calling `s`: HSPICE rejects the
    // deck (a call cycle). A path stops at the line that calls `s` inside an
    // instance of it, with the reason (design.md decision "Hierarchy"), at
    // once
    Net net = load_text(folder, "dotted_states",
                    "* t\n.subckt s p\nxa p s\nxa.xa p s\nr1 p 0 1\n.ends\nxa 1 s\nxa.xa 1 s\n");
    const auto cycle = [&](const string& path) {
        const Clock::time_point at = Clock::now();
        const Reply<ElementInfo> e = net.element_info(path);
        const auto took = time_since(at);
        EXPECT_TRUE(e.failed_with(QueryError::Kind::BadArgument)) << e.error.message;
        EXPECT_TRUE(contains(e.error.message, "inside an instance of it")) << e.error.message;
        EXPECT_LT(took, time_limit(50ms)) << took.count() << " ms";
    };
    cycle(dotted("xa", 60) + ".zz");
    for (const std::size_t count : {std::size_t{1999}, std::size_t{2000}})
        cycle(dotted("xa", count) + ".r1");
    // the top-level `xa.xa`: `xa` of `xa` makes no instance
    EXPECT_EQ(info(net, "xa.xa.r1").def, "s");
    // a dead end at every level (`xa.xa` calls an undefined name): the error
    // is built once, at the end
    net = load_text(folder, "dotted_dead_ends",
                    "* t\n.subckt s p\nxa p s\nxa.xa p dead\nr1 p 0 1\n.ends\nxa 1 s\n");
    // (`xa` calls `s` inside an instance of it: the path stops there too)
    const Clock::time_point start = Clock::now();
    const Reply<ElementInfo> got = net.element_info(dotted("xa", 20000) + ".r1");
    const auto took = time_since(start);
    EXPECT_TRUE(got.failed_with(QueryError::Kind::BadArgument)) << got.error.message;
    EXPECT_TRUE(contains(got.error.message, "inside an instance of it")) << got.error.message;
    EXPECT_LT(took, time_limit(5s)) << took.count() << " ms";
    EXPECT_EQ(info(net, "xa.r1").def, "s");
}

TEST(HierWalkCost, ANameThatALargeLevelDoesNotHave) {
    string text = "* t\n";
    for (std::size_t k = 0; k < 40000; ++k) text += "r" + to_string(k) + " a 0 1\n";
    TempFolder folder;
    const Net net = load_text(folder, "large", text);
    const Clock::time_point start = Clock::now();
    const QueryError error = net.element_info("r40000").err();
    const auto took = time_since(start);
    EXPECT_LT(took, time_limit(500ms)) << took.count() << " ms";
    EXPECT_FALSE(error.suggestions.empty());
}
