// Where a name is looked up: `.option parhier`, the scopes of an instance
// path, `X`-line overrides, `resolve_param` scopes and `top=`.
#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <tuple>
#include <vector>

#include "query_values.h"

using namespace query_values;
using std::string;

namespace {

std::vector<StepKind> kinds_of(const Resolved& r) {
    std::vector<StepKind> kinds;
    for (const ChainStep& s : r.chain)
        kinds.push_back(s.kind);
    return kinds;
}

std::optional<double> step_value(const ChainStep& s) { return opt(s.has_value, s.value); }

} // namespace

// The chain lists the definitions that gave the value; the winner of the name
// the element uses comes last (decks `parhier_*`).
TEST(ValuesScopes, ChainShowsWinner) {
    for (const auto& [name, kind, want, shown_want] :
         std::vector<std::tuple<string, StepKind, double, string>>{
             {"parhier_global", StepKind::GlobalParam, 4.0, "4"},
             {"parhier_default", StepKind::GlobalParam, 4.0, "4"},
             {"parhier_local", StepKind::InstanceOverride, 3.0, "3"},
         }) {
        Net net = load_deck(name);
        const Resolved r = param_of(net, "x1.r1", "r");
        EXPECT_EQ(value_of(r), want) << name;
        ASSERT_FALSE(r.chain.empty()) << name;
        EXPECT_EQ(r.chain[0].kind, StepKind::ElementParam) << name;
        const ChainStep& last = r.chain.back();
        EXPECT_EQ(last.kind, kind) << name;
        EXPECT_EQ(step_value(last), want) << name;
        EXPECT_TRUE(contains(last.text, shown_want)) << name << ": " << last.text;
        EXPECT_TRUE(last.has_loc);
        // resolve_param in the instance scope gives the same winner
        const Resolved p = net.resolve_param("x1", "WhoWins").get();
        EXPECT_EQ(value_of(p), want) << name;
        ASSERT_FALSE(p.chain.empty());
        EXPECT_EQ(p.chain.back().kind, kind);
    }
    // a scope chain: x10.xi.r10 of nested_global is u = w*5 with the
    // top-level w = 9 (HSPICE: 45)
    const Resolved r = param_of(load_deck("nested_global"), "x10.xi.r10", "r");
    EXPECT_EQ(value_of(r), 45.0);
    ASSERT_EQ(kinds_of(r),
              (std::vector<StepKind>{StepKind::ElementParam, StepKind::InstanceOverride,
                                     StepKind::GlobalParam}));
    EXPECT_EQ(r.chain[1].scope, "x10.xi");
    EXPECT_EQ(r.chain[2].scope, "");
}

// `resolve_param`: a scope path names an instance (or `""`, the top level,
// also in a bare netlist); an unknown name gives close names.
TEST(ValuesScopes, ResolveParamScopes) {
    Net net = load_deck("inherit");
    const std::optional<double> want = value_of(param_of(net, "x1.xc.r2", "r"));
    EXPECT_EQ(want, 4.0);
    // a device path is not a scope
    EXPECT_TRUE(net.resolve_param("x1.xc.r2", "k").failed_with(QueryError::Kind::BadArgument));
    EXPECT_EQ(value_of(net.resolve_param("x1.xc", "k").get()), want);
    EXPECT_EQ(value_of(net.resolve_param("X1", "kk").get()), 3.0);
    const Reply<Resolved> missing = net.resolve_param("x1.xc", "kkk");
    ASSERT_TRUE(missing.failed_with(QueryError::Kind::NotFound)) << missing.error.message;
    const std::vector<string>& suggestions = missing.error.suggestions;
    EXPECT_NE(std::find(suggestions.begin(), suggestions.end(), "kk"), suggestions.end())
        << joined(suggestions);
    // a bare netlist: the top-level `.param` lines still resolve
    TempFolder folder;
    const string bare = write_deck(
        folder, "bare", {{"main.sp", ".subckt cell a b w=1\nr1 a b w\n.ends\n.param top=5\n"}});
    net = load(bare);
    EXPECT_EQ(value_of(net.resolve_param("", "top").get()), 5.0);
    EXPECT_FALSE(net.resolve_element("x1.r1").ok);
    // `top=` makes the subckt the root: its defaults are its values
    net = load_top(bare, "cell");
    const Resolved r = param_of(net, "r1", "r");
    EXPECT_EQ(value_of(r), 1.0);
    ASSERT_FALSE(r.chain.empty());
    EXPECT_EQ(r.chain.back().kind, StepKind::SubcktDefault);
}

// Why a question has no answer: no scope has the name (with the names that
// are close), or the path names no scope or no element.
TEST(ValuesScopes, WhyThereIsNoAnswer) {
    TempFolder folder;
    Net net = load_text(folder, "no_answer",
                        "* t\n.param a=1 width=4u\n.subckt cell p n a=2\n.param ten='a*10'\n"
                        "r1 p n ten\n.ends\nx1 in out cell a=3\nx3 in out nocell a=1\n"
                        "r9 in out 1k\n");
    using Kind = QueryError::Kind;
    for (const auto& [scope, name, kind, message] :
         std::vector<std::tuple<string, string, Kind, string>>{
             {"x1", "widt", Kind::NotFound, "no parameter named `widt`; did you mean width?"},
             {"x1", "zzz", Kind::NotFound, "no parameter named `zzz`"},
             // a parameter in the body of the cell is not one of the top level
             {"", "ten", Kind::NotFound, "no parameter named `ten`"},
             {"r9", "a", Kind::BadArgument, "`r9` is a resistor, not a subckt instance"},
             {"x1.r1", "a", Kind::BadArgument, "`x1.r1` is a resistor"},
             {"x3", "a", Kind::BadArgument,
              "calls subckt `nocell`, which has no visible definition"},
             {"x7", "a", Kind::NotFound, "no element named `x7`"},
         }) {
        const QueryError e = net.resolve_param(scope, name).err();
        EXPECT_EQ(e.kind, kind) << scope << " " << name;
        EXPECT_TRUE(contains(e.message, message)) << e.message;
    }
    EXPECT_TRUE(net.resolve_param("x1", "zzz").err().suggestions.empty());
    const QueryError root = net.resolve_element("").err();
    EXPECT_EQ(root.kind, Kind::BadArgument);
    EXPECT_EQ(root.message, "the path is empty: it names the root, not an element");
    EXPECT_EQ(net.resolve_element("x1.nope").err().message, "no element named `x1.nope`");
}

// The text of an `X`-line override is evaluated in the scope of the instance
// that the line makes (decks `ovr_scope_local`, `ovr_scope_child_global`,
// `ovr_scope_more_local`); the overridden name itself comes from the scope
// above (deck `ovr_self_local`), and with none there HSPICE rejects the deck
// (`ovr_self_global`); `m` is evaluated in the line's scope (deck
// `ovr_scope_more_local`).
TEST(ValuesScopes, OverrideScope) {
    Net net = load_deck("ovr_scope_local");
    Resolved p = net.resolve_param("x1", "l").get();
    EXPECT_EQ(value_of(p), 6.0);
    std::vector<std::pair<StepKind, string>> steps;
    for (const ChainStep& s : p.chain)
        steps.emplace_back(s.kind, s.scope);
    EXPECT_EQ(steps, (std::vector<std::pair<StepKind, string>>{{StepKind::InstanceOverride, "x1"},
                                                               {StepKind::SubcktDefault, "x1"}}));
    // the `X` line itself: its overrides in the new instance's scope
    const ElementParams ep = net.resolve_element("x2").get();
    EXPECT_EQ(ep.kind, "instance");
    EXPECT_EQ(names_of(ep.params), (std::vector<string>{"w", "l"}));
    EXPECT_EQ(value_of(param(ep, "l")), 15.0);
    EXPECT_EQ(value_of(param(ep, "w")), 5.0);
    net = load_deck("ovr_scope_child_global");
    EXPECT_EQ(value_of(net.resolve_param("x1", "l").get()), 6.0);
    net = load_deck("ovr_self_local");
    p = net.resolve_param("x1", "w").get();
    EXPECT_EQ(value_of(p), 12.0);
    ASSERT_FALSE(p.chain.empty());
    EXPECT_EQ(p.chain.back().kind, StepKind::GlobalParam);
    EXPECT_EQ(value(net, "x1", "w"), 12.0);
    net = load_deck("ovr_self_global");
    for (const Resolved& r : {param_of(net, "x1.r1", "r"), param_of(net, "x1", "w")}) {
        const string why = unresolved(r);
        EXPECT_TRUE(contains(why, "cannot redefine parameter to itself")) << why;
    }
    net = load_deck("ovr_scope_more_local");
    EXPECT_EQ(value(net, "x2", "m"), 2.0) << "m in the line's scope";
    EXPECT_EQ(value(net, "x1", "l"), 6.0);
    // an `X` line with no visible definition: the scope of an override
    // expression is not known; a number has its value
    TempFolder folder;
    net = load_text(folder, "ovr_unbound",
                    "* t\n.param k=2\nv1 1 0 1\nx1 1 0 nosuch w=3 l='k*2'\n.end\n");
    EXPECT_EQ(value_of(param_of(net, "x1", "w")), 3.0);
    EXPECT_TRUE(contains(unresolved(param_of(net, "x1", "l")), "no visible definition"));
}

// Under GLOBAL a definition above a new instance beats the override on its `X`
// line (decks `nested_global`, `parhier_global`): `resolve_element` on the `X`
// line gives the override's own value, with a caveat that names the winning
// definition and the value the instance uses (which `resolve_param` gives).
// Under LOCAL the override wins.
TEST(ValuesScopes, ShadowedOverrideCaveat) {
    Net net = load_deck("nested_global");
    for (const auto& [path, name, own, used, shown_used, winner] :
         std::vector<std::tuple<string, string, double, double, string, string>>{
             {"x7.xi", "q", 5.0, 2.0, "2", "the `.subckt` default of `x7`"},
             {"x6.xi", "p", 5.0, 3.0, "3", "the `X`-line override of `x6`"},
             {"x8.xi", "s", 7.0, 6.0, "6", "the body `.param` of `x8`"},
         }) {
        const Resolved p = param_of(net, path, name);
        EXPECT_EQ(value_of(p), own) << path;
        const string shown = "the instance uses " + name + " = " + shown_used + " (";
        EXPECT_TRUE(caveats_hold(p, shown) && caveats_hold(p, winner))
            << path << ": " << joined(p.caveats);
        EXPECT_EQ(value_of(net.resolve_param(path, name).get()), used);
    }
    // x9.xm.xi: `t=8` loses to x9's `t=4`; x10.xi: `u` is defined nowhere
    // above, so the override wins and has no caveat
    EXPECT_TRUE(caveats_hold(param_of(net, "x9.xm.xi", "t"), "t = 4"));
    Resolved p = param_of(net, "x10.xi", "u");
    EXPECT_TRUE(p.caveats.empty()) << joined(p.caveats);
    p = param_of(load_deck("parhier_global"), "x1", "whowins");
    EXPECT_EQ(value_of(p), 3.0);
    EXPECT_TRUE(caveats_hold(p, "the top-level `.param`") && caveats_hold(p, "whowins = 4"))
        << joined(p.caveats);
    // LOCAL: the override wins, no caveat
    EXPECT_TRUE(param_of(load_deck("parhier_local"), "x1", "whowins").caveats.empty());
    // a winner of 0 is written `0`
    TempFolder folder;
    net = load_text(folder, "shadow_zero",
                    "* t\n.param z=0\n.subckt c a b z=1\nr1 a b 'z+1'\n.ends\nx1 1 0 c z=5\nv1 1 "
                    "0 1\n.end\n");
    p = param_of(net, "x1", "z");
    EXPECT_TRUE(caveats_hold(p, "z = 0 ")) << joined(p.caveats);
    // the override text and the winning value share the caveats of the
    // `.alter` and of the sweep of `p`: each is listed once
    net = load_text(folder, "shadow_dup",
                    "* t\n.param p=1k\n.subckt cell a b p=5\nrc a b p\n.ends\nv1 1 0 1\n"
                    "x2 1 0 cell p='p*2'\n.dc p 1k 2k 100\n.alter\n.param p=3k\n.end\n");
    p = param_of(net, "x2", "p");
    EXPECT_TRUE(caveats_hold(p, "p = 1000 (")) << joined(p.caveats);
    for (const char* part : {"changed by .alter #1", "swept by .dc"}) {
        EXPECT_EQ(std::count_if(p.caveats.begin(), p.caveats.end(),
                                [&](const string& c) { return contains(c, part); }),
                  1)
            << part << ": " << joined(p.caveats);
    }
}

// `top` set to a nested definition: the definitions it is written inside are
// scopes too (docs/HSPICE.md, "Choices not probed").
TEST(ValuesScopes, TopNestedScopes) {
    TempFolder folder;
    const string main =
        write_deck(folder, "top_nested",
                   {{"main.sp", "* t\n.subckt outer a b k=5\n.param q=7\n.subckt deep c d\nr1 c d "
                                "'k+q'\n.ends\nxd a b deep\n.ends\nx1 1 0 outer\n.end\n"}});
    load(main);
    Net net = load_top(main, "outer>deep");
    EXPECT_EQ(value(net, "r1", "r"), 12.0);
    const Resolved k = net.resolve_param("", "k").get();
    EXPECT_EQ(value_of(k), 5.0);
    // the scopes of `top=` and the definitions it is written inside have no
    // instance path
    ASSERT_FALSE(k.chain.empty());
    EXPECT_EQ(k.chain[0].scope, "(outer)");
}

// Under `parhier=local`, a body `.param` or a default that reads its own name
// reads it at the level above, and a value passed whose text leads back to
// it is computed, as a whole, at the level above (decks `q_cycle_*`). A loop
// at the top level stays an error.
TEST(ValuesScopes, LocalSelfReadIsNoCycle) {
    const string head = "* t\n.option parhier=local\n.model n nmos level=54\n";
    TempFolder folder;
    for (const auto& [name, body, path, w] :
         std::vector<std::tuple<string, string, string, double>>{
             {"passed_loop",
              ".param k=2 c=1u\n.subckt s d g a=1u\n.param c='a*3'\nM1 d g 0 0 n l=c "
              "w=a\n.ends\nX1 d g s a='c*k'\n",
              "x1.m1", 2e-6},
             {"body_self",
              ".param w=2u\n.subckt c d g s b\n.param w='w*3'\nM1 d g s b n l=1u "
              "w=w\n.ends\nx1 d g s b c\n",
              "x1.m1", 6e-6},
             {"default_self",
              ".param w=2u\n.subckt c d g s b w='w*3'\nM1 d g s b n l=1u w=w\n.ends\nx1 d g s "
              "b c\n",
              "x1.m1", 6e-6},
             {"self_two_levels",
              ".subckt leaf d g s b\n.param w='w*3'\nM1 d g s b n l=1u w=w\n.ends\n.subckt mid "
              "d g s b\n.param w=1u\nx1 d g s b leaf\n.ends\nx1 d g s b mid\n",
              "x1.x1.m1", 3e-6},
             {"passed_loop_other",
              ".param a=1u k=2\n.subckt c d g s b\n.param q='a*3'\nM1 d g s b n l=1u "
              "w=a\n.ends\nx1 d g s b c a='q*k'\n.param q=5u\n",
              "x1.m1", 10e-6},
             {"passed_loop_top",
              ".param k=2 c=7u\n.subckt cc d g s b\n.param c='a*3'\nM1 d g s b n l=1u "
              "w=a\n.ends\nx1 d g s b cc a='c*k'\n",
              "x1.m1", 14e-6},
         }) {
        Net net = load_text(folder, name, head + body + "V1 d 0 1\n.end\n");
        approx(value(net, path, "w"), w);
    }
    Net net = load_text(folder, "passed_loop_l",
                        head + ".param k=2 c=1u\n.subckt s d g a=1u\n.param c='a*3'\nM1 d g 0 0 "
                               "n l=c w=a\n.ends\nX1 d g s a='c*k'\nV1 d 0 1\n.end\n");
    approx(value(net, "x1.m1", "l"), 6e-6);
    // values passed that read each other: the first on the line is computed
    // above, and the others from it
    net = load_text(folder, "passed_ring",
                    head + ".param d=1 e=2 f=3\n.subckt s a b d=0 e=0 f=0\nR1 a b 'd'\nR2 a b "
                           "'e'\nR3 a b 'f'\n.ends\nX1 1 0 s d='e' e='f' f='d'\n.end\n");
    for (const char* name : {"x1.r2", "x1.r3", "x1.r1"}) approx(value(net, name, "r"), 2);
    // a true loop at the top level keeps its error
    net = load_text(folder, "top_loop", head + ".param a=b b=a\nR1 1 0 'a'\n.end\n");
    EXPECT_TRUE(starts_with(unresolved(param_of(net, "r1", "r")), "cycle:"));
}

// The answer names the parameter asked for, and its chain starts there, also
// for a chain too long for one pass of the evaluation, and for a definition
// from far above, which has a caveat.
TEST(ValuesScopes, TheChainStartsAtTheNameAskedFor) {
    TempFolder folder;
    string body = "* t\n.param P0='p1+1'\n";
    for (int k = 1; k < 300; ++k) {
        body += ".param p" + std::to_string(k) + "='p" + std::to_string(k + 1) + "+1'\n";
    }
    body += ".param p300=0\n";
    string path;
    for (int k = 0; k < 40; ++k) {
        body += ".subckt s" + std::to_string(k) + " a\nX1 a s" + std::to_string(k + 1) +
                "\n.ends\n";
        path += k == 0 ? "x1" : ".x1";
    }
    body += ".subckt s40 a\nR1 a 0 1\n.ends\nX1 n s0\n.end\n";
    Net net = load_text(folder, "long_chain", body);
    for (const string& scope : {string(), path}) {
        const Resolved p = net.resolve_param(scope, "p0").get();
        EXPECT_EQ(value_of(p), 300.0);
        EXPECT_EQ(p.name, "P0");
        ASSERT_EQ(p.chain.size(), 301u);
        EXPECT_EQ(p.chain[0].name, "P0");
        EXPECT_EQ(p.chain[1].name, "p1");
        EXPECT_EQ(p.caveats.size(), scope.empty() ? 0u : 1u);
    }
}

// Only a top-level `.option parhier` sets the mode, and a bare `.option
// parhier` means local (decks `oph_sub`, `oph_flag`).
TEST(ValuesScopes, ParhierOptionForms) {
    TempFolder folder;
    Net net = load_text(folder, "parhier_in_subckt",
                        "* t\n.param k=1u\n.model n nmos level=54\n.subckt z d g\n.option "
                        "parhier=local\n.ends\n"
                        ".subckt s d g k=2u\nM1 d g 0 0 n l=k w=1u\n.ends\nX1 d g s\nV1 d 0 "
                        "1\n.end\n");
    EXPECT_EQ(net.summary().parhier, "global");
    approx(value(net, "x1.m1", "l"), 1e-6);
    net = load_text(folder, "parhier_bare",
                    "* t\n.option parhier\n.param k=1u\n.model n nmos level=54\n"
                    ".subckt s d g k=2u\nM1 d g 0 0 n l=k w=1u\n.ends\nX1 d g s\nV1 d 0 1\n.end\n");
    EXPECT_EQ(net.summary().parhier, "local");
    approx(value(net, "x1.m1", "l"), 2e-6);
    const std::vector<DiagnosticRow> d = net.diagnostics(std::nullopt).get().items;
    EXPECT_TRUE(of_code(d, "bad_option_value").empty()) << shown(d);
}
