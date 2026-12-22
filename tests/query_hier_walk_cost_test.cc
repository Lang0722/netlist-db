// The cost of the instance-path walk: paths with many readings (instance
// names with a `.`), deep scoped chains and large top levels answer in time
// linear or polynomial in the path.
#include <gtest/gtest.h>

#include <chrono>
#include <string>
#include <tuple>
#include <vector>

#include "query_hier.h"

using namespace query_hier;
using std::string;
using std::to_string;
using Clock = std::chrono::steady_clock;

namespace {

long long millis_since(Clock::time_point start) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
}

// The reviewer chain: `s_i` nests and calls `z`, and calls `s_{i+1}` with
// `xa` and `s_{i+2}` with `xa.xa`
string expo(std::size_t n) {
    string t = "* t\n";
    for (std::size_t i = 0; i < n + 3; ++i) {
        t += ".subckt s" + to_string(i) + " p\n.subckt z p\nrz p 0 " + to_string(i + 1) +
             "\n.ends\nxz p z\n";
        if (i < n + 2) t += "xa p s" + to_string(i + 1) + "\n";
        if (i < n + 1) t += "xa.xa p s" + to_string(i + 2) + "\n";
        t += "r1 p 0 1\n.ends\n";
    }
    return t + "x0 1 s0\n";
}

// The reviewer pairs: `p_i` calls `d_{i+1}` with `xa`, `p_{i+1}` with
// `xa.xb` and `q` with `xq`, and `d_i` nests a `q` and calls `p_i`
string pairs(std::size_t n) {
    string t = "* t\n.subckt q n\nrq n 0 1\n.ends\n";
    for (std::size_t i = 1; i < n + 2; ++i) {
        const string s = to_string(i);
        t += ".subckt p" + s + " n\n";
        if (i <= n) t += "xa n d" + to_string(i + 1) + "\nxa.xb n p" + to_string(i + 1) + "\n";
        t += "xq n q\nr1 n 0 1\n.ends\n.subckt d" + s +
             " n\n.subckt q n\nrq n 0 2\n.ends\nrq n 0 1\nxb n p" + s + "\n.ends\n";
    }
    return t + "xa 1 d1\nxa.xb 1 p1\n";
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

TEST(HierWalkCost, WalkContextsArePairs) {
    // the paths of the reviewer chains have many readings, but the walk
    // answers on every deck that the hierarchy analysis handles
    TempFolder folder;
    int answered = 0;
    for (std::size_t n = 12; n <= 18; ++n) {
        for (const auto& [kind, text, path, def] :
             std::vector<std::tuple<string, string, string, string>>{
                 {"expo", expo(n), "x0." + repeated("xa.", n) + "r1", "s" + to_string(n)},
                 // each `xa.xb` reaches the next `p`: `p{n}`
                 {"pairs", pairs(n), dotted("xa.xb", n) + ".r1", "p" + to_string(n)},
             }) {
            const string name = kind + to_string(n);
            Net net = load_text(folder, "walk_" + name, text);
            if (!with_code(net, "hierarchy_too_large").empty()) {
                // HSPICE expands it, but the analysis stopped: the walk may
                // refuse the path, with the reason
                EXPECT_TRUE(kind == "pairs" && n > 15) << name;
                const Reply<ElementInfo> e = net.element_info(path);
                if (e.ok) {
                    EXPECT_EQ(e.answer.def, def) << name;
                } else {
                    EXPECT_TRUE(e.failed_with(QueryError::Kind::BadArgument))
                        << name << ": " << e.error.message;
                    EXPECT_TRUE(contains(e.error.message, "too many readings")) << e.error.message;
                }
                continue;
            }
            EXPECT_EQ(net.summary().errors, 0u) << name;
            const ElementInfo e = info(net, path);
            EXPECT_EQ(e.def, def) << name;
            EXPECT_EQ(e.path, path) << name;
            ++answered;
        }
    }
    // every expo deck and the pairs decks to 15
    EXPECT_GE(answered, 11);
}

TEST(HierWalkCost, WalkIsLinearOnADeepScopedChain) {
    // each `s_i` nests `q` and calls it, then calls `s_{i+1}`: each level is
    // a lookup scope, so the context of each instance on the path is one
    // more than its parent's. The analysis stops (hierarchy_too_large) but
    // the walk still answers, in time and memory linear in the depth
    const std::size_t n = 12000;
    string text = "* t\n";
    for (std::size_t i = 0; i < n; ++i) {
        text += ".subckt s" + to_string(i) + " a\n.subckt q a\nrq a 0 1\n.ends\nxq a q\nx1 a s" +
                to_string(i + 1) + "\n.ends\n";
    }
    text += ".subckt s" + to_string(n) + " a\nr1 a 0 1\n.ends\nx0 1 s0\n";
    TempFolder folder;
    Net net = load_text(folder, "walk_deep_chain", text);
    const string path = "x0" + repeated(".x1", n) + ".r1";
    const Clock::time_point start = Clock::now();
    const ElementInfo e = info(net, path);
    const long long ms = millis_since(start);
    EXPECT_EQ(e.def, "s" + to_string(n));
    // the `q` of the deepest level
    const ElementInfo q = info(net, "x0" + repeated(".x1", n - 1) + ".xq.rq");
    EXPECT_EQ(q.def, "s" + to_string(n - 1) + ">q");
    EXPECT_LT(ms, 2000) << ms << " ms";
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
    const long long ms = millis_since(start);
    EXPECT_LT(ms, 1500) << ms << " ms";
}

TEST(HierWalkCost, WalkIsPolynomial) {
    // instance names with a `.` give a path many readings. The walk keeps
    // one instance for each (place in the path, definition, lookup context),
    // so the readings do not multiply
    const std::size_t n = 60;
    TempFolder folder;
    Net net = load_text(folder, "walk_scoped_chain", scoped_chain(n));
    EXPECT_TRUE(problems(net).empty()) << shown(problems(net));
    Clock::time_point start = Clock::now();
    Reply<ElementInfo> got = net.element_info("x0." + repeated("xa.", n) + "nosuch");
    long long ms = millis_since(start);
    EXPECT_TRUE(got.failed_with(QueryError::Kind::NotFound)) << got.error.message;
    EXPECT_LT(ms, 50) << ms << " ms";
    EXPECT_EQ(info(net, "x0." + repeated("xa.", n) + "r1").def, "s" + to_string(n));

    net = load_text(folder, "walk_scoped_pairs", scoped_pairs(n));
    EXPECT_TRUE(problems(net).empty()) << shown(problems(net));
    start = Clock::now();
    got = net.element_info(dotted("xa.xb", 60) + ".zz");
    ms = millis_since(start);
    EXPECT_TRUE(got.failed_with(QueryError::Kind::NotFound)) << got.error.message;
    EXPECT_LT(ms, 50) << ms << " ms";
    EXPECT_EQ(info(net, dotted("xa.xb", 60) + ".r1").def, "p60");

    // each level has `xa` and `xa.xa`, both calling `s`: HSPICE rejects the
    // deck (a call cycle). A path stops at the line that calls `s` inside an
    // instance of it, with the reason (design.md decision "Hierarchy"), at
    // once
    net = load_text(folder, "dotted_states",
                    "* t\n.subckt s p\nxa p s\nxa.xa p s\nr1 p 0 1\n.ends\nxa 1 s\nxa.xa 1 s\n");
    const auto cycle = [&](const string& path) {
        const Clock::time_point at = Clock::now();
        const Reply<ElementInfo> e = net.element_info(path);
        const long long took = millis_since(at);
        EXPECT_TRUE(e.failed_with(QueryError::Kind::BadArgument)) << e.error.message;
        EXPECT_TRUE(contains(e.error.message, "inside an instance of it")) << e.error.message;
        EXPECT_LT(took, 50) << took << " ms";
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
    start = Clock::now();
    got = net.element_info(dotted("xa", 20000) + ".r1");
    ms = millis_since(start);
    EXPECT_TRUE(got.failed_with(QueryError::Kind::BadArgument)) << got.error.message;
    EXPECT_TRUE(contains(got.error.message, "inside an instance of it")) << got.error.message;
    EXPECT_LT(ms, 5000) << ms << " ms";
    EXPECT_EQ(info(net, "xa.r1").def, "s");
}

TEST(HierWalkCost, ANameThatALargeLevelDoesNotHave) {
    string text = "* t\n";
    for (std::size_t k = 0; k < 40000; ++k) text += "r" + to_string(k) + " a 0 1\n";
    TempFolder folder;
    const Net net = load_text(folder, "large", text);
    const Clock::time_point start = Clock::now();
    const QueryError error = net.element_info("r40000").err();
    EXPECT_LT(millis_since(start), 500);
    EXPECT_FALSE(error.suggestions.empty());
}
