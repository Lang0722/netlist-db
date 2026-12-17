// The evaluation of one value: cycles, depth and work limits, comparisons,
// unparsed element letters. (The time of one answer on a big deck is in the
// perf gate, tests/perf/.)
#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include "query_golden.h"

using namespace query_golden;
using std::string;

// A name that refers to itself through other names is unresolved, with the
// cycle in the reason; no number is given.
TEST(GoldenEvaluation, CycleUnresolved) {
    TempFolder folder;
    Net net = load_text(folder, "cycle",
                        "* t\n.param a='b+1' b='a*2' c=3\nv1 1 0 1\nr1 1 0 a\nr2 1 0 c\n"
                        ".subckt s p q\n.param z='z+1'\nrz p q z\n.ends\nx1 1 0 s\n.end\n");
    string why = unresolved(param(net.resolve_element("r1").get(), "r"));
    EXPECT_TRUE(contains(why, "cycle") && contains(why, "a -> b -> a")) << why;
    EXPECT_EQ(value(net, "r2", "r"), 3.0);
    why = unresolved(param(net.resolve_element("x1.rz").get(), "r"));
    EXPECT_TRUE(contains(why, "z -> z")) << why;
    EXPECT_TRUE(contains(unresolved(net.resolve_param("", "b").get()), "cycle"));
}

// A reference chain of 5000 names resolves, with no stack overflow: the
// engine settles a long chain from its far end (src/eval/evaluation.cc
// `settle`).
TEST(GoldenEvaluation, DeepChainNoOverflow) {
    string text = "* t\n.param p0=1\n";
    for (int k = 1; k < 5000; ++k) {
        text += ".param p" + std::to_string(k) + "='p" + std::to_string(k - 1) + "+1'\n";
    }
    text += "v1 1 0 1\nr1 1 0 p4999\nr2 1 0 p50\n.end\n";
    TempFolder folder;
    Net net = load_text(folder, "deep", text);
    EXPECT_EQ(value(net, "r1", "r"), 5000.0);
    EXPECT_EQ(value(net, "r2", "r"), 51.0);
}

// The limits of one call: calls of functions with the same arguments are
// computed once (2^18 calls of `f0` in `f18(1)`, in time); deep chains of
// names and long sums have values; a number out of range is no number.
TEST(GoldenEvaluation, LimitsOfOneCall) {
    string text = "* t\n.param f0(x)='x'\n";
    for (int i = 1; i <= 18; ++i) {
        const string p = "f" + std::to_string(i - 1);
        text += ".param f" + std::to_string(i) + "(x)='" + p + "(2*x)+" + p + "(2*x+1)'\n";
    }
    text += "v1 1 0 1\nr1 1 0 'f18(1)'\nr2 1 0 'f10(1)'\n.end\n";
    TempFolder folder;
    Net net = load_text(folder, "budget", text);
    const auto start = std::chrono::steady_clock::now();
    // f18(1) = f0(2^18) + ... + f0(2^19 - 1)
    EXPECT_EQ(value(net, "r1", "r"), 103079084032.0);
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(30));
    // f10(1) = f0(1024) + ... + f0(2047)
    int sum = 0;
    for (int k = 1024; k < 2048; ++k)
        sum += k;
    EXPECT_EQ(value(net, "r2", "r"), double(sum));
    text = "* t\n.param p0=1\n";
    for (int k = 1; k <= 300; ++k) {
        text += ".param p" + std::to_string(k) + "='p" + std::to_string(k - 1) + "+1'\n";
    }
    // h1 = 1+1+...+1 (200 ones), h{k} = h{k-1}+1+...+1 (199 ones)
    auto ones = [](std::size_t n) { return chain_of("1", n, "+"); };
    text += ".param h1='" + ones(200) + "'\n";
    for (int k = 2; k <= 12; ++k) {
        text += ".param h" + std::to_string(k) + "='h" + std::to_string(k - 1) + "+" + ones(199) +
                "'\n";
    }
    text += ".param big=1e400\nv1 1 0 1\nr1 1 0 p300 tc1=p100\n"
            "r2 1 0 h8\nr3 1 0 h12\nr4 1 0 1e400\nr5 1 0 big\n.end\n";
    net = load_text(folder, "limits", text);
    EXPECT_EQ(value(net, "r1", "r"), 301.0);
    EXPECT_EQ(value(net, "r1", "tc1"), 101.0);
    EXPECT_EQ(value(net, "r2", "r"), double(200 + 199 * 7));
    EXPECT_EQ(value(net, "r3", "r"), double(200 + 199 * 11));
    for (const char* path : {"r4", "r5"}) {
        const Resolved r = param(net.resolve_element(path).get(), "r");
        EXPECT_TRUE(contains(unresolved(r), "bad number `1e400`")) << path;
    }
}

// An E line is read as the engine reads it (element_values): its gain by
// place and its keys.
TEST(GoldenEvaluation, ControlledSourceValues) {
    TempFolder folder;
    Net net = load_text(folder, "letters",
                        "* t\n.param g=2\nv1 1 0 1\ne1 2 0 1 0 2 max=g\nr1 2 0 1k\n.end\n");
    const ElementParams ep = net.resolve_element("e1").get();
    EXPECT_TRUE(ep.caveats.empty()) << joined(ep.caveats);
    EXPECT_EQ(names_of(ep.params), (std::vector<string>{"gain", "max"}));
    for (const Resolved& p : ep.params)
        EXPECT_EQ(value_of(p), 2.0) << p.name;
}

// Two values within a relative 1e-13 are equal, for all six comparisons, as
// the model selector reads them (decks `cmp_*`, `eq_edge`).
TEST(GoldenEvaluation, CompareWithinTolerance) {
    TempFolder folder;
    Net net = load_text(folder, "cmp_near",
                        "* t\n.model n nmos level=54\n.param fin=0.016u\n.subckt mac d g tw=1u\n"
                        ".param rv='(tw==0.048u)?1u:2u'\n.param low='(tw<=0.048u)?1u:2u'\n"
                        "M0 d g 0 0 n l=rv w=low\n.ends\nX1 d g mac tw='fin*3'\nV1 d 0 1\n.end\n");
    approx(value(net, "x1.m0", "l"), 1e-6);
    approx(value(net, "x1.m0", "w"), 1e-6);
    // 0.1*3 is 0.30000000000000004 in doubles
    net = load_text(folder, "cmp_six",
                    "* t\n.param a='0.1*3' b=0.3\n"
                    ".param c_lt='a<b' c_le='a<=b' c_gt='a>b' c_ge='a>=b' c_eq='a==b' "
                    "c_ne='a!=b'\n.param c_tiny='1e-300==0'\nR1 1 0 1k\n.end\n");
    for (const auto& [name, want] : std::vector<std::pair<string, double>>{
             {"c_lt", 0.0},
             {"c_le", 1.0},
             {"c_gt", 0.0},
             {"c_ge", 1.0},
             {"c_eq", 1.0},
             {"c_ne", 0.0},
             // no absolute margin (deck `eq_edge`)
             {"c_tiny", 0.0},
         }) {
        EXPECT_EQ(value_of(net.resolve_param("", name).get()), want) << name;
    }
}

// `asin` and `acos` out of range give 0 with a caveat: HSPICE reads 0 with
// the warning "Reset value of asin(  2.00) to zero" (decks `eng_asin_range`,
// `eng_acos_range` of `scripts/hspice_kit/engines`).
TEST(GoldenEvaluation, EngAsinRange) {
    TempFolder folder;
    Net net = load_text(folder, "eng_asin_range",
                        "* t\n.param z=0\n.param p0 = 'asin(2)' p1 = 'acos(-2)' p2 = 'asin(0.5)'\n"
                        "v0 n0 0 'p0'\nr0 n0 0 1k\n.end\n");
    for (const auto& [name, call] :
         std::vector<std::pair<string, string>>{{"p0", "`asin(2)`"}, {"p1", "`acos(-2)`"}}) {
        const Resolved p = net.resolve_param("", name).get();
        EXPECT_EQ(value_of(p), 0.0) << name;
        EXPECT_TRUE(std::any_of(
            p.caveats.begin(), p.caveats.end(),
            [&](const string& c) { return contains(c, call) && contains(c, "HSPICE reads 0"); }))
            << name << ": " << joined(p.caveats);
    }
    const Resolved p = net.resolve_param("", "p2").get();
    EXPECT_TRUE(p.has_value);
    approx(p.value, std::asin(0.5));
    EXPECT_TRUE(p.caveats.empty()) << joined(p.caveats);
}

// The query engine gives HSPICE's value on each deck of the engine kit
// (`scripts/hspice_kit/engines`, HSPICE P-2019.06-SP1-1). In a deck, the
// `.op` voltage of node `nN` is the value of `.param pN`. HSPICE rejects
// `max` and `min` with other than two arguments, and there `pN` has no
// value.
TEST(GoldenEvaluation, EngineKitValues) {
    using Want = std::vector<std::optional<double>>;
    const std::optional<double> none;
    const std::vector<std::pair<string, Want>> cases = {
        {"eng_div_zero", {1e28}},
        {"eng_zero_div_zero", {0.0}},
        {"eng_tiny_true", {2.0, 1.0, 0.0}},
        {"eng_lt_tol", {2.0, 2.0, 1.0}},
        {"eng_exp_large", {5.5406e-6, 2.7703e-6}},
        {"eng_exp_huge", {5.540e34}},
        {"eng_log_zero", {-64.4724}},
        {"eng_db_zero", {-560.0}},
        {"eng_asin_range", {0.0}},
        {"eng_acos_range", {0.0}},
        {"eng_pow_zero_neg", {0.0}},
        {"eng_pow_zero", {0.0, 0.0, 0.0}},
        {"eng_max_three", {none, none}},
        {"eng_max_one", {none}},
    };
    for (const auto& [deck, want] : cases) {
        Net net = load(repo("scripts/hspice_kit/engines/" + deck + "/deck.sp"));
        for (std::size_t n = 0; n < want.size(); ++n) {
            const std::optional<double> got =
                value_of(net.resolve_param("", "p" + std::to_string(n)).get());
            // (the listing gives four or five digits)
            const bool same =
                got && want[n] ? *got == *want[n] || close_golden(*got, *want[n]) : got == want[n];
            EXPECT_TRUE(same) << deck << " p" << n << ": got " << ::testing::PrintToString(got)
                              << ", HSPICE " << ::testing::PrintToString(want[n]);
        }
    }
}
