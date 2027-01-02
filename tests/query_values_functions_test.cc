// `.param` functions: their scope, the creation order of instances under
// LOCAL, calls in function bodies, and built-in function names.
#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <string>
#include <tuple>
#include <vector>

#include "query_values.h"
#include "time_limit.h"

using namespace query_values;
using std::string;

// `.param f(a,b)` functions: GLOBAL looks at the top level first, then down the
// instance path (decks `func_scope`, `func_two_levels_global`); LOCAL looks at
// the scope of the call, then up the path, nearest first, then at the top level
// (decks `func_scope_local`, `ovr_self_combo`, `func_levels_local`;
// `FunctionCreationOrder` pins the exception). A function defined only in a
// subckt is visible there and below. A free name in the body is resolved where
// the function is defined, also for a function defined in a subckt (decks
// `func_free_local`, `func_nested_local`).
TEST(ValuesFunctions, ParamFunctionScope) {
    // the argument list can go on on a `+` line (deck `func_args_plus`)
    Net net = load_deck("func_args_plus");
    EXPECT_EQ(net.summary().errors, 0u);
    EXPECT_EQ(value(net, "r1", "r"), 3000.0);
    for (const auto& [name, own] : std::vector<std::pair<string, double>>{
             {"func_scope", 2000.0}, {"func_scope_local", 3000.0}}) {
        net = load_deck(name);
        EXPECT_EQ(value(net, "x1.r1", "r"), own) << name;
        EXPECT_EQ(value(net, "x1.xl.rl", "r"), 2000.0) << name;
        EXPECT_EQ(value(net, "x2.xl.rg", "r"), 5000.0) << name;
        EXPECT_EQ(function_scopes(param_of(net, "x2.xl.rg", "r")), std::vector<string>{"x2"})
            << name << ": g is defined in x2's subckt";
    }
    Resolved r = param_of(load_deck("func_free_local"), "x1.r1", "r");
    EXPECT_EQ(value_of(r), 2000.0);
    EXPECT_TRUE(r.caveats.empty()) << joined(r.caveats);
    TempFolder folder;
    net = load_text(folder, "funcs",
                    "* t\n.param f(x)='x*2' k=10 h(x)='x*k'\nv1 1 0 1\n"
                    ".subckt a n1 n2\n.param g(x)='x+100' k=1\nra n1 n2 'f(3)+g(1)'\nrh n1 n2 "
                    "'h(2)'\nxb n1 n2 b\n.ends\n"
                    ".subckt b n1 n2\nrb n1 n2 'g(2)'\n.ends\n"
                    ".subckt c n1 n2\n.param f(x)='x*3'\nrc n1 n2 'f(2)'\nrg n1 n2 'g(2)'\n.ends\n"
                    "x1 1 0 a\nx2 1 0 c\nr0 1 0 'f(5)'\nr9 1 0 'g(1)'\n.end\n");
    r = param_of(net, "x1.ra", "r");
    EXPECT_EQ(value_of(r), 107.0);
    Pairs funcs;
    for (const ChainStep& step : r.chain) {
        if (step.kind == StepKind::ParamFunction) funcs.emplace_back(step.name, step.scope);
    }
    EXPECT_EQ(funcs, (Pairs{{"f", ""}, {"g", "x1"}}));
    EXPECT_EQ(value(net, "x1.xb.rb", "r"), 102.0);
    EXPECT_EQ(value(net, "x2.rc", "r"), 4.0) << "GLOBAL: the top-level f";
    EXPECT_EQ(value(net, "r0", "r"), 10.0);
    for (const char* path : {"x2.rg", "r9"}) {
        const string why = unresolved(param_of(net, path, "r"));
        EXPECT_TRUE(contains(why, "g")) << path << ": " << why;
    }
    // `k` in the body of the top-level `h` is the top-level k = 10, not the k =
    // 1 of the calling subckt (deck `func_free_local`)
    r = param_of(net, "x1.rh", "r");
    EXPECT_EQ(value_of(r), 20.0);
    EXPECT_TRUE(r.caveats.empty()) << joined(r.caveats);
    // under LOCAL, `k` in the body of `a`'s `q` is `a`'s k = 1, also when `q`
    // is called from `b` below it, whose default is k = 7 (deck
    // `func_nested_local`: x3.xk.r3)
    net = load_text(folder, "funcs_local",
                    "* t\n.option parhier=local\n.param k=10\nv1 1 0 1\n"
                    ".subckt a n1 n2\n.param k=1 q(x)='x*k'\nrq n1 n2 'q(2)'\nxb n1 n2 b\n.ends\n"
                    ".subckt b n1 n2 k=7\nrq n1 n2 'q(2)'\n.ends\nx1 1 0 a\n.end\n");
    for (const char* path : {"x1.rq", "x1.xb.rq"}) {
        r = param_of(net, path, "r");
        EXPECT_EQ(value_of(r), 2.0) << path;
        expect_caveat(r, "", path);
    }
    net = load_deck("func_nested_local");
    for (const auto& [path, want] : std::vector<std::pair<string, double>>{
             {"x1.r1", 2000.0}, {"x2.xk.r2", 5000.0}, {"x3.xk.r3", 2000.0}}) {
        r = param_of(net, path, "r");
        EXPECT_EQ(value_of(r), want) << path;
        expect_caveat(r, "", path);
    }
    // two instance levels above the call define `g`, the top level does not:
    // GLOBAL takes the outer one (deck `func_two_levels_global`), LOCAL the
    // nearer one (deck `ovr_self_combo`); a call in an `X`-line override uses
    // the new instance's scope (LOCAL: `cf`'s `f`, deck `func_three_local`)
    for (const string mode : {"global", "local"}) {
        net = load_text(folder, "funcs_levels_" + mode,
                        "* t\n.option parhier=" + mode +
                            "\n.param f(x)='x*2'\nv1 1 0 1\n"
                            ".subckt a n1 n2\n.param g(x)='x+1'\nxb n1 n2 b\n.ends\n"
                            ".subckt b n1 n2\n.param g(x)='x+2'\nxc n1 n2 c\n.ends\n"
                            ".subckt c n1 n2\nrg n1 n2 'g(10)'\n.ends\n"
                            ".subckt cf n1 n2 w=1\n.param f(x)='x*3'\nrw n1 n2 w\n.ends\n"
                            "x1 1 0 a\nx2 1 0 cf w='f(1)'\n.end\n");
        EXPECT_EQ(value(net, "x1.xb.xc.rg", "r"), mode == "local" ? 12.0 : 11.0) << mode;
        EXPECT_EQ(value(net, "x2", "w"), mode == "local" ? 3.0 : 2.0) << mode;
    }
    // Deck `funcs`: a two-argument function
    EXPECT_EQ(value(load_deck("funcs"), "rf", "r"), 7.0);
}

// Under LOCAL a call takes the nearest function definition up its instance
// path, except when an instance that HSPICE creates before it evaluated the
// same text and took the top-level one (decks `func_scope_local`,
// `func_sticky_local`, `func_sticky_ovr_local`): then the answer gives the
// top-level value, with a caveat that names that instance.
TEST(ValuesFunctions, FunctionCreationOrder) {
    for (const auto& [name, path, first] : std::vector<std::tuple<string, string, string>>{
             {"func_scope_local", "x1.xl.rl", "`xt`"},
             {"func_sticky_local", "x1.xl.rc", "`x0.xl`"},
         }) {
        const Resolved r = param_of(load_deck(name), path, "r");
        EXPECT_EQ(value_of(r), 2000.0) << name;
        expect_caveat(r, first, name);
        EXPECT_EQ(function_scopes(r), std::vector<string>{""}) << name << ": the top-level f";
    }
    // the instance created first takes its parent's f, with no caveat
    Net net = load_deck("func_sticky_local");
    Resolved r = param_of(net, "x3.xl.rd", "r");
    EXPECT_EQ(value_of(r), 3000.0);
    EXPECT_TRUE(r.caveats.empty()) << joined(r.caveats);
    // a deeper instance created later: `x2.xm.xl` (no f above) comes after
    // `x1.xl` (under cf), so x1.xl keeps cf's f
    TempFolder folder;
    net = load_text(folder, "func_order",
                    "* t\n.option parhier=local\n.param f(x)='x*2'\nv1 1 0 1\n"
                    ".subckt leaf a b\nrl a b 'f(1)'\n.ends\n"
                    ".subckt cf a b\n.param f(x)='x*3'\nxl a b leaf\n.ends\n"
                    ".subckt m a b\nxl a b leaf\n.ends\n.subckt w a b\nxm a b m\n.ends\n"
                    "x2 1 0 w\nx1 1 0 cf\n.end\n");
    EXPECT_EQ(value(net, "x1.xl.rl", "r"), 3.0);
    EXPECT_EQ(value(net, "x2.xm.xl.rl", "r"), 2.0);
    // the unit is the text (deck `func_sticky_ovr_local`): a `.subckt` default
    // that the `X` line of the first instance overrides does not count
    // (x1.xl.rd); the override text of one `X` line counts for the instances it
    // makes (x3.xm.xl.ro, also on the `X` line itself); any earlier instance
    // counts, not only the first (cf6, then w6, then cf6)
    net = load_deck("func_sticky_ovr_local");
    for (const auto& [path, want, first] : std::vector<std::tuple<string, double, string>>{
             {"x1.xl.rd", 3000.0, ""},
             {"x3.xm.xl.ro", 2000.0, "`x2.xm.xl`"},
             {"x4.xl.rb", 3000.0, ""},
             {"x6.xl.rb", 2000.0, "`x5.xl`"},
         }) {
        r = param_of(net, path, "r");
        EXPECT_EQ(value_of(r), want) << path;
        expect_caveat(r, first, path);
    }
    EXPECT_EQ(value(net, "x3.xm.xl", "v"), 2000.0);
    // two `X` lines with one override text count separately (x5.xl.ro); a body
    // `.param` and a `.subckt` default count (deck `rcl_quoted_sticky_local`)
    net = load_deck("rcl_quoted_sticky_local");
    r = param_of(net, "x5.xl.ro", "r");
    EXPECT_TRUE(r.caveats.empty()) << joined(r.caveats);
    for (const auto& [path, first] :
         std::vector<std::pair<string, string>>{{"x1.xl.rp", "`x0.xl`"}, {"x3.xl.rh", "`x2.xl`"}}) {
        r = param_of(net, path, "r");
        EXPECT_EQ(value_of(r), 2000.0) << path;
        expect_caveat(r, first, path);
    }
}

// The creation-order check of `.param` functions reads at most 4000000 `X`
// lines in one search (src/hier/order.h kMaxOrderLines); after that, a call
// takes the nearest definition with a caveat. Many functions over a wide
// top level answer in time.
TEST(ValuesFunctions, FunctionCreationOrderBounded) {
    auto deck = [](bool distinct) {
        string s = "* t\n.option parhier=local\nv1 1 0 1\n.subckt w a b\nrw a b 1\n.ends\n";
        std::vector<string> calls;
        for (int i = 0; i < 200; ++i)
            calls.push_back("f" + std::to_string(i) + "(1)");
        for (int i = 0; i < 200; ++i)
            s += ".param f" + std::to_string(i) + "(x)='x*2'\n";
        s += ".subckt leaf a b\nrl a b '" + joined(calls, "+") +
             "'\n.ends\n.subckt mid a b\nxl a b leaf\n.ends\n.subckt cf a b\n";
        for (int i = 0; i < 200; ++i)
            s += ".param f" + std::to_string(i) + "(x)='x*3'\n";
        s += "xm a b mid\n.ends\n";
        if (distinct) {
            for (int i = 0; i < 200; ++i) {
                s += ".subckt u" + std::to_string(i) + " a b\n.param f" + std::to_string(i) +
                     "(x)='x*5'\n.ends\n";
            }
        }
        for (int k = 0; k < 25000; ++k)
            s += "xw" + std::to_string(k) + " 1 0 w\n";
        return s + "xc 1 0 cf\n.end\n";
    };
    TempFolder folder;
    for (const bool distinct : {false, true}) {
        const string name = distinct ? "bounded_true" : "bounded_false";
        Net net = load_text(folder, name, deck(distinct));
        const auto start = std::chrono::steady_clock::now();
        const Resolved r = param_of(net, "xc.xm.xl.rl", "r");
        const auto took = std::chrono::steady_clock::now() - start;
        EXPECT_EQ(value_of(r), 600.0) << name;
        // the engine bounds each search, not one call: no search here reads
        // more than kMaxOrderLines `X` lines
        EXPECT_FALSE(caveats_hold(r, "more than 4000000")) << name << ": " << joined(r.caveats);
        EXPECT_LT(took, time_limit(10s));
    }
}

// A call in a function body takes the nearest definition, with no
// creation-order rule (deck `sticky_lazy_local`: x5.xc.rh, x7.xc.rk). The other
// forms of the probe: a body `.param` that the `X` line of the first instance
// overrides does not count (x1.xl.rp), a body `.param` or a ternary branch that
// the first instance does not use counts (x9.xl.ru, x3.xl.rq), and an argument
// hides a parameter of the same name (r11, x10.ry, x12.rz; deck
// `func_global_more` under GLOBAL).
TEST(ValuesFunctions, FunctionBodyNearest) {
    Net net = load_deck("sticky_lazy_local");
    for (const auto& [path, want, first] : std::vector<std::tuple<string, double, string>>{
             {"x5.xc.rh", 3000.0, ""},
             {"x7.xc.rk", 3000.0, ""},
             {"x1.xl.rp", 3000.0, ""},
             {"x3.xl.rq", 2000.0, "`x2.xl`"},
             {"x9.xl.ru", 2000.0, "`x8.xl`"},
             {"r11", 3000.0, ""},
             {"x10.ry", 3000.0, ""},
             {"x12.rz", 5000.0, ""},
         }) {
        const Resolved r = param_of(net, path, "r");
        EXPECT_EQ(value_of(r), want) << path;
        expect_caveat(r, first, path);
    }
    // the body of `h` uses `cf3`'s `f`: a chain step of `f` in `x5`
    EXPECT_EQ(function_scopes(param_of(net, "x5.xc.rh", "r"), "f"), std::vector<string>{"x5"});
    net = load_deck("func_global_more");
    for (const auto& [path, want] : std::vector<std::pair<string, double>>{
             {"x1.rk", 9000.0},
             {"r2", 3000.0},
             {"x3.ry", 5000.0},
             {"x4.xc.rc", 3000.0},
             {"x5.xh.xk.rh", 3000.0},
             {"x6.xm.xk.rq", 4000.0},
         }) {
        EXPECT_EQ(value(net, path, "r"), want) << path;
    }
}

// A `.param` function with the name of a built-in function hides it where it is
// visible, and the built-in is used elsewhere (decks `func_shadow_top`,
// `func_shadow_sub`, `func_shadow_scope`). The instance that HSPICE creates
// first among those that evaluate a text decides the kind of function for the
// later ones: x2.xk.rk uses the built-in after x4.rk did, and x8.xk.rk2, which
// finds no `.param` `sgn` after x7.xk.rk2 used one, makes HSPICE reject the
// deck (`func_shadow_more`, `func_shadow_more_local`; x7.xk.rk2 gets a caveat).
// A call in a function body takes the nearest `.param` function, else the
// built-in, with no such rule (decks `builtin_body_global`,
// `builtin_body_global_rev`, `builtin_local`: (4)), and with a top-level
// `.param` function of the name, the rule of `func_sticky_local` applies under
// LOCAL (`builtin_local`: (1), (2)).
TEST(ValuesFunctions, BuiltinFunctionNames) {
    EXPECT_EQ(value(load_deck("func_shadow_top"), "r1", "r"), 3000.0);
    EXPECT_EQ(value(load_deck("func_shadow_sub"), "x1.rs", "r"), 7000.0);
    for (const string name : {"func_shadow_scope", "func_shadow_more", "func_shadow_more_local"}) {
        Net net = load_deck(name);
        for (const auto& [path, want] : std::vector<std::pair<string, double>>{
                 {"x1.rm", 16000.0},
                 {"x2.rs", 7000.0},
                 {"r3", 1000.0},
                 {"x4.rk", 1000.0},
                 {"r5", 4000.0},
                 {"x6.rd", 8000.0},
             }) {
            const Resolved r = param_of(net, path, "r");
            EXPECT_EQ(value_of(r), want) << name << ": " << path;
            expect_caveat(r, "", name + ": " + path);
        }
        Resolved r = param_of(net, "x2.xk.rk", "r");
        EXPECT_EQ(value_of(r), 1000.0) << name;
        expect_caveat(r, "`x4`", name);
        if (name == "func_shadow_scope") continue;
        // x7.xk.rk2 keeps its value, with a caveat: a later instance of the
        // text makes HSPICE reject the deck
        r = param_of(net, "x7.xk.rk2", "r");
        EXPECT_EQ(value_of(r), 7000.0) << name;
        EXPECT_TRUE(caveats_hold(r, "HSPICE rejects this deck") && caveats_hold(r, "`x8.xk`"))
            << name << ": " << joined(r.caveats);
        const string why = unresolved(param_of(net, "x8.xk.rk2", "r"));
        EXPECT_TRUE(contains(why, "rejects") && contains(why, "a later one finds none"))
            << name << ": " << why;
    }
    // with no `.param` function of the name anywhere, the built-in; in a
    // function body, the nearest `.param` function, else the built-in
    TempFolder folder;
    Net net = load_text(folder, "builtin_body",
                        "* t\n.param g(x)='max(x,3)*1k'\nv1 1 0 1\nr1 1 0 'max(1,2)*1k'\n"
                        ".subckt cm a b\n.param max(a,b)='a+b'\nrm a b 'g(1)'\n.ends\nx1 1 0 "
                        "cm\n.end\n");
    EXPECT_EQ(value(net, "r1", "r"), 2000.0);
    EXPECT_EQ(value(net, "x1.rm", "r"), 3000.0);
    for (const auto& [name, path, want, caveat] :
         std::vector<std::tuple<string, string, double, string>>{
             {"builtin_body_global", "x1.xc.rh", 1000.0, ""},
             {"builtin_body_global", "x2.xc.rh", 7000.0, ""},
             {"builtin_body_global", "x3.r3", 1000.0, ""},
             {"builtin_body_global", "r4", 4000.0, ""},
             {"builtin_body_global", "r5", 3000.0, ""},
             {"builtin_body_global", "x7.rd", 12000.0, ""},
             {"builtin_body_global_rev", "x1.xc.rh", 7000.0, ""},
             {"builtin_body_global_rev", "x2.xc.rh", 1000.0, ""},
             {"builtin_local", "x2.xk.rk", 2000.0, "`x1.xk`"},
             {"builtin_local", "x3.xk.rk2", 7000.0, ""},
             {"builtin_local", "x4.xk.rk2", 2000.0, ""},
             {"builtin_local", "x6.xk.ra", 1000.0, "`x5`"},
             {"builtin_local", "x7.xc.rh", 1000.0, ""},
             {"builtin_local", "x8.xc.rh", 6000.0, ""},
         }) {
        const Resolved r = param_of(load_deck(name), path, "r");
        EXPECT_EQ(value_of(r), want) << name << ": " << path;
        expect_caveat(r, caveat, name + ": " + path);
    }
}

// The built-in functions that HSPICE P-2019.06 computes in a `.param` (`ln`,
// `round`, ...), and a `.param` function of the same name hides one.
TEST(ValuesFunctions, MoreBuiltinFunctions) {
    TempFolder folder;
    Net net = load_text(folder, "more_builtins",
                        "* t\n.model n nmos level=54\n.param a='round(2.5)*1u' b='ln(2)'\n"
                        ".param trunc(x)='x*10' c='trunc(2.5)'\nM1 d g 0 0 n l=a w=1u\nV1 d 0 "
                        "1\n.end\n");
    approx(value(net, "m1", "l"), 3e-6);
    // HSPICE prints ln(2) = 6.9314718056e-01
    const Resolved b = net.resolve_param("", "b").get();
    EXPECT_TRUE(b.has_value);
    approx(b.value, std::log(2.0));
    EXPECT_EQ(value_of(net.resolve_param("", "c").get()), 25.0);
    // `limit` is a statistical function: its nominal value in a `.param`,
    // and HSPICE stops on it inside an expression ("cannot be defined in
    // expressions directly", as for `agauss`)
    net = load_text(folder, "limit_func",
                    "* t\n.param pl=limit(1k,0.1k)\nr1 1 0 pl\nr2 1 0 'limit(1k,0.1k)'\nv1 1 0 "
                    "1\n.end\n");
    const Resolved r = param_of(net, "r1", "r");
    EXPECT_EQ(value_of(r), 1000.0);
    EXPECT_TRUE(caveats_hold(r, "`limit`")) << joined(r.caveats);
    const string why = unresolved(param_of(net, "r2", "r"));
    EXPECT_TRUE(contains(why, "limit") && contains(why, "directly")) << why;
}
