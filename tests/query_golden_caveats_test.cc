// The caveats of an answer: `.alter` blocks, sweeps, statistical functions,
// `m` <= 0, and the choices that HSPICE was not run on.
#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <tuple>
#include <vector>

#include "query_golden.h"

using namespace query_golden;
using std::string;

namespace {

bool caveats_hold(const std::vector<string>& caveats, std::string_view part) {
    return any_holds(caveats, part);
}

} // namespace

// A statistical function in a `.param` gives its nominal value with a caveat
// (golden `stat_nominal`). Directly in an element expression, HSPICE rejects
// it (golden `stat_direct`): unresolved, naming the function.
TEST(GoldenCaveats, StatCaveat) {
    Net net = golden("stat_nominal");
    for (const auto& [path, f, want] : std::vector<std::tuple<string, string, double>>{
             {"ra", "agauss", 1e3},
             {"rg", "gauss", 2e3},
             {"ru", "aunif", 3e3},
             {"rn", "unif", 4e3},
         }) {
        const Resolved r = param_of(net, path, "r");
        EXPECT_EQ(value_of(r), want);
        bool found = false;
        for (const string& c : r.caveats)
            found |= contains(c, "`" + f + "`") && contains(c, "nominal");
        EXPECT_TRUE(found) << path << ": " << joined(r.caveats);
    }
    net = golden("stat_direct");
    const string why = unresolved(param_of(net, "rd", "r"));
    EXPECT_TRUE(contains(why, "agauss") && contains(why, "directly")) << why;
}

// A parameter or element that an `.alter` block changes gets a caveat; the
// value is the first run's (golden `alter`).
TEST(GoldenCaveats, AlterCaveat) {
    Net net = golden("alter");
    const Resolved r = param_of(net, "r1", "r");
    EXPECT_EQ(value_of(r), 1000.0);
    EXPECT_TRUE(caveats_hold(r, ".alter #1")) << joined(r.caveats);
    const ElementParams ep = net.resolve_element("r2").get();
    EXPECT_EQ(value_of(param(ep, "r")), 2000.0);
    EXPECT_TRUE(caveats_hold(ep.caveats, ".alter #2")) << joined(ep.caveats);
    const Resolved p = net.resolve_param("", "p").get();
    EXPECT_EQ(value_of(p), 1000.0);
    EXPECT_TRUE(caveats_hold(p, ".alter #1"));
}

// `.alter` blocks: a caveat for an `X` line of the path that a block
// replaces, for a `.temp` of a block, and for a `.param` function that a
// block defines again; the values are the first run's.
TEST(GoldenCaveats, AlterMoreCaveats) {
    TempFolder folder;
    Net net = load_text(folder, "alter_more",
                        "* t\n.param f(x)='x*2'\nv1 1 0 1\n.subckt s a b w=1\nr1 a b w\nr2 a b "
                        "'temper'\nr3 a b 'f(1)'\n.ends\n"
                        "x1 1 0 s w=5\n.op\n.alter\nx1 1 0 s w=9\n.temp 100\n.param "
                        "f(x)='x*3'\n.end\n");
    ElementParams ep = net.resolve_element("x1.r1").get();
    EXPECT_EQ(value_of(param(ep, "r")), 5.0);
    EXPECT_TRUE(caveats_hold(ep.caveats, ".alter #1")) << joined(ep.caveats);
    EXPECT_TRUE(caveats_hold(net.resolve_param("x1", "w").get(), ".alter #1"));
    Resolved r = param_of(net, "x1.r2", "r");
    EXPECT_EQ(value_of(r), 25.0);
    EXPECT_TRUE(caveats_hold(r, "first run has no `.temp`") &&
                caveats_hold(r, "set again by .alter #1"))
        << joined(r.caveats);
    r = param_of(net, "x1.r3", "r");
    EXPECT_EQ(value_of(r), 2.0);
    EXPECT_TRUE(caveats_hold(r, "defined again by .alter #1")) << joined(r.caveats);
    // `.option tnom`, `.option scale` and a `.model` card of a block
    net = load_text(folder, "alter_opts",
                    "* t\n.temp 125\n.option scale=1e-6\n.model rm r\n.model nch nmos "
                    "level=1\nv1 1 0 1\n"
                    "rr 1 0 rm 1k\nr1 1 0 1k tc1=0.004\nm1 1 1 0 0 nch w=2 l=1\n.op\n"
                    ".alter\n.option tnom=50 scale=2e-6\n.model rm r tc1=1\n.end\n");
    for (const auto& [path, name, part] : std::vector<std::tuple<string, string, string>>{
             {"rr", "r", "defines the model again"},
             {"r1", "r", "`.option tnom` is set again by .alter #1"},
             {"m1", "w", "`.option scale` is set again by .alter #1"},
         }) {
        r = param_of(net, path, name);
        EXPECT_TRUE(caveats_hold(r, part)) << path << ": " << joined(r.caveats);
    }
    // `.option parhier` in a block: the first run's value, with a caveat
    net = load_text(folder, "alter_parhier",
                    "* t\n.param w=4\nv1 1 0 1\n.subckt cc a b w=2\nr1 a b w\n.ends\nx1 1 0 cc "
                    "w=3\n.op\n.alter\n.option parhier=local\n.end\n");
    ep = net.resolve_element("x1.r1").get();
    EXPECT_EQ(value_of(param(ep, "r")), 4.0);
    const string part = "`.option parhier` is set again by .alter #1";
    EXPECT_TRUE(caveats_hold(ep.caveats, part)) << joined(ep.caveats);
    const Resolved p = net.resolve_param("x1", "w").get();
    EXPECT_TRUE(caveats_hold(p, part)) << joined(p.caveats);
}

// A name that a first-run analysis sweeps (`.dc`, a `sweep` of `.tran`,
// `.ac` or `.noise`, a `.data` block that they name) gives a caveat on an
// answer that uses it: the value is the nominal one, the deck's, which is the
// `.op` value (golden `sweep_op`). The caveat is not probed. HSPICE
// P-2019.06 ignores `.step` with a warning (golden `step_param`,
// `step_plain`, `step_lin`), so it sweeps nothing.
TEST(GoldenCaveats, SweepCaveat) {
    TempFolder folder;
    Net net = load_text(folder, "sweep",
                        "* t\n.param rval=2k rb=1k rc=3k rd=4k\nv1 1 0 1\nv2 2 0 2\n"
                        "r1 1 0 'rval*2'\nr2 1 0 rb\nr3 1 0 rc\nr4 1 0 rd\nr5 1 0 1k tc1=0.001\n"
                        ".subckt s a b rval=7\nrs a b rval\n.ends\nx1 1 0 s\n"
                        ".dc rval 1k 3k 1k v2 0 1 0.5\n"
                        ".data d1 rb\n+ 1k\n+ 2k\n.enddata\n"
                        ".tran 1n 10n sweep data=d1\n.ac dec 10 1 1g sweep temp -40 125 5\n.op\n"
                        ".step param re 1 2 1\nr6 1 0 re\n.param re=5\n"
                        ".alter\n.dc rd 1 2 1\n.end\n");
    Resolved r = param_of(net, "r6", "r");
    EXPECT_FALSE(caveats_hold(r, "swept")) << joined(r.caveats);
    for (const string name : {"step_param", "step_plain", "step_lin"}) {
        Net step = golden(name);
        r = param_of(step, "r1", "r");
        EXPECT_EQ(value_of(r), 2000.0);
        EXPECT_FALSE(caveats_hold(r, "swept")) << name << ": " << joined(r.caveats);
        EXPECT_EQ(step.summary().errors, 0u) << name;
        const std::vector<DiagnosticRow> d = step.diagnostics(std::nullopt).get().items;
        EXPECT_TRUE(std::any_of(d.begin(), d.end(),
                                [](const DiagnosticRow& x) {
                                    return x.code == "unknown_command" && x.level == "warning" &&
                                           contains(x.message, "ignores it with a warning");
                                }))
            << name << ": " << shown(d);
    }
    // the second variable of `.dc` after a typed first sweep (`lin`, `dec`,
    // `oct`, `poi`), after `start=`/`stop=`/`step=`, and after values that
    // are names
    Net two = load_text(folder, "sweep_two",
                        "* t\n.param p1=1 p2=2 p3=3 p4=4 p5=5 p6=6 p7=7 vmax=1\nv1 1 0 1\n"
                        "r1 1 0 p1\nr2 1 0 p2\nr3 1 0 p3\nr4 1 0 p4\nr5 1 0 p5\nr6 1 0 p6\nr7 1 0 "
                        "p7\n"
                        ".dc v1 lin 11 0 1 p1 lin 3 1k 3k\n.dc v1 dec 10 1 100 p2 0 1 0.5\n"
                        ".dc v1 oct 2 1 4 p3 oct 2 1 4\n.dc v1 poi 3 0 0.5 1 p4 poi 2 1 2\n"
                        ".dc v1 start=0 stop=1 step=0.1 p5 0 1 0.5\n.dc v1 0 vmax 0.1 p6 0 1 0.5\n"
                        ".end\n");
    for (const string path : {"r1", "r2", "r3", "r4", "r5", "r6"}) {
        r = param_of(two, path, "r");
        EXPECT_TRUE(caveats_hold(r, "`p" + path.substr(1) + "` is swept by .dc"))
            << path << ": " << joined(r.caveats);
    }
    EXPECT_FALSE(caveats_hold(param_of(two, "r7", "r"), "swept"));
    // the values of a sweep are not swept names
    EXPECT_TRUE(caveats_hold(param_of(two, "v1", "dc"), "`v1` is swept by .dc"));
    r = two.resolve_param("", "vmax").get();
    EXPECT_FALSE(caveats_hold(r, "swept")) << joined(r.caveats);
    r = param_of(net, "r1", "r");
    EXPECT_EQ(value_of(r), 4000.0);
    EXPECT_TRUE(caveats_hold(r, "`rval` is swept by .dc at") && caveats_hold(r, "nominal value"))
        << joined(r.caveats);
    r = param_of(net, "r2", "r");
    EXPECT_TRUE(caveats_hold(r, "swept by .tran") && caveats_hold(r, "`.data` block `d1`"))
        << joined(r.caveats);
    // not swept: `rc`; `rd` only in an `.alter` block
    for (const char* path : {"r3", "r4"}) {
        r = param_of(net, path, "r");
        EXPECT_FALSE(caveats_hold(r, "swept")) << path << ": " << joined(r.caveats);
    }
    // under GLOBAL the swept top-level `rval` beats the subckt default;
    // under LOCAL the default wins, and it is not swept
    r = param_of(net, "x1.rs", "r");
    EXPECT_EQ(value_of(r), 2000.0);
    EXPECT_TRUE(caveats_hold(r, "`rval` is swept")) << joined(r.caveats);
    Net local = load_text(folder, "sweep_local",
                          "* t\n.option parhier=local\n.param rval=2k\nv1 1 0 1\n"
                          ".subckt s a b rval=7\nrs a b rval\n.ends\nx1 1 0 s\n.dc rval 1k 3k "
                          "1k\n.end\n");
    r = param_of(local, "x1.rs", "r");
    EXPECT_EQ(value_of(r), 7.0);
    EXPECT_FALSE(caveats_hold(r, "swept")) << joined(r.caveats);
    // a swept source and a swept temperature
    EXPECT_TRUE(caveats_hold(param_of(net, "v2", "dc"), "`v2` is swept by .dc"));
    EXPECT_FALSE(caveats_hold(param_of(net, "v1", "dc"), "swept"));
    r = param_of(net, "r5", "r");
    EXPECT_TRUE(caveats_hold(r, "`temp` is swept by .ac")) << joined(r.caveats);
    r = net.resolve_param("", "rval").get();
    EXPECT_TRUE(caveats_hold(r, "swept by .dc")) << joined(r.caveats);
    // under GLOBAL a swept top-level `.param` beats an `X`-line override:
    // the override's caveat gives the value that the instance uses, and the
    // sweep of that value
    Net ovr = load_text(folder, "sweep_ovr",
                        "* t\n.param p=1k\nv1 1 0 1\n.subckt cell a b p=1\nrc a b p\n.ends\n"
                        "x2 1 0 cell p=9\n.dc p 1k 2k 100\n.end\n");
    const Resolved p = param_of(ovr, "x2", "p");
    EXPECT_EQ(value_of(p), 9.0);
    EXPECT_TRUE(caveats_hold(p, "the instance uses p = 1000") &&
                caveats_hold(p, "`p` is swept by .dc"))
        << joined(p.caveats);
}

// A caveat that users read names no internal document.
TEST(GoldenCaveats, SweepCaveatHasNoInternalCitation) {
    TempFolder folder;
    Net net = load_text(folder, "sweep_citation",
                        "* t\n.param pv=1k\nv1 1 0 1\nr1 1 0 pv\n.dc pv 1k 2k 1k\n.end\n");
    const Resolved r = param_of(net, "r1", "r");
    EXPECT_TRUE(caveats_hold(r, "`pv` is swept by .dc")) << joined(r.caveats);
    EXPECT_FALSE(caveats_hold(r, "spec")) << joined(r.caveats);
}

// An answer gives all its caveats, each once.
TEST(GoldenCaveats, EveryCaveatIsGiven) {
    const int n = 60;
    string text = "* t\nv1 1 0 1\n";
    std::vector<string> sum;
    for (int i = 1; i <= n; ++i) {
        const string p = "p" + std::to_string(i);
        text += ".param " + p + "=" + std::to_string(i) + "\n.dc " + p + " 0 1 0.5\n";
        sum.push_back(p);
    }
    text += "r1 1 0 '" + joined(sum, "+") + "'\n.end\n";
    TempFolder folder;
    Net net = load_text(folder, "caveats_many", text);
    const Resolved r = param_of(net, "r1", "r");
    EXPECT_EQ(value_of(r), double(n * (n + 1) / 2));
    EXPECT_EQ(r.caveats.size(), std::size_t{n}) << joined(r.caveats);
    for (int i = 1; i <= n; ++i) {
        const string swept = "`p" + std::to_string(i) + "` is swept";
        EXPECT_EQ(std::count_if(r.caveats.begin(), r.caveats.end(),
                                [&](const string& c) { return starts_with(c, swept); }),
                  1)
            << "p" << i;
    }
    // one name: one caveat
    EXPECT_EQ(net.resolve_param("", "p1").get().caveats.size(), 1u);
}

// `m` <= 0 through an expression: HSPICE rejects the deck (golden
// `elem_m_zero`), so the value has a caveat.
TEST(GoldenCaveats, MExpressionNotPositive) {
    TempFolder folder;
    Net net = load_text(folder, "mexpr",
                        "* t\n.param mz=0\nv1 1 0 1\nr1 1 0 1k m=mz\nr2 1 0 1k m=0\n.end\n");
    const Resolved m = param_of(net, "r1", "m");
    EXPECT_EQ(value_of(m), 0.0);
    EXPECT_TRUE(caveats_hold(m, "HSPICE rejects")) << joined(m.caveats);
    const ElementParams r2 = net.resolve_element("r2").get();
    EXPECT_TRUE(caveats_hold(r2.caveats, "`r2` has `m=0`")) << joined(r2.caveats);
}

// `m` <= 0 from an expression on an `X` line of the path: HSPICE rejects the
// deck (golden `m_expr_zero`), so the answers below it have a caveat.
TEST(GoldenCaveats, MExpressionOnPath) {
    Net net = golden("m_expr_zero");
    ElementParams ep = net.resolve_element("x1.xq.r2").get();
    EXPECT_EQ(value_of(param(ep, "r")), 1000.0);
    EXPECT_TRUE(caveats_hold(ep.caveats, "m_expr_zero")) << joined(ep.caveats);
    TempFolder folder;
    net = load_text(folder, "m_path",
                    "* t\n.param k=3\nv1 1 0 1\n.subckt s a b k=1\nr1 a b 1k\n.ends\n"
                    "x1 1 0 s m='1-2'\nx2 1 0 s m='k-1'\n.end\n");
    ep = net.resolve_element("x1.r1").get();
    EXPECT_TRUE(caveats_hold(ep.caveats, "HSPICE rejects")) << joined(ep.caveats);
    EXPECT_TRUE(caveats_hold(net.resolve_param("x1", "k").get(), "HSPICE rejects"));
    // `m='k-1'` in the line's scope: 3 - 1 (not the instance's 1 - 1)
    ep = net.resolve_element("x2.r1").get();
    EXPECT_TRUE(ep.caveats.empty()) << joined(ep.caveats);
}

// The parameter forms that HSPICE was not run on (golden/NOTES.md, "Choices
// not probed"): a function that calls itself, a statistical function in an
// `X` line override, a `.model` card in a subckt, a third number after a
// name value, several temperatures.
TEST(GoldenCaveats, UnprobedChoices) {
    TempFolder folder;
    Net net = load_text(folder, "unprobed",
                        "* t\n.temp 30\n.temp 60\n.param f(x)='x<1 ? 1 : x*f(x-1)' rval=2k\nv1 1 0 "
                        "1\n"
                        ".subckt s a b w=1\n.model rm r\nr1 a b rm\nr2 a b 'w*2'\n.ends\n"
                        "x1 1 0 s w='agauss(1,0.1,3)'\nx2 1 0 s w=3\nrf 1 0 'f(3)'\nr9 1 0 rm "
                        "0.004\n"
                        "r8 1 0 rval 0.004 1e-5 3\nrt 1 0 'temper'\n.end\n");
    // a function that calls itself with other arguments has the value of its
    // calls when they end (the engine: only calls nested more than
    // kMaxCallDepth deep have no value)
    EXPECT_EQ(value(net, "rf", "r"), 6.0);
    // a statistical function in an `X`-line override is not an element
    // value: its nominal value, with a caveat (the engine's rule)
    Resolved r = param_of(net, "x1.r2", "r");
    EXPECT_EQ(value_of(r), 2.0);
    EXPECT_TRUE(caveats_hold(r, "`agauss` gives its nominal")) << joined(r.caveats);
    EXPECT_EQ(value(net, "x2.r2", "r"), 6.0);
    // the card in the subckt is visible from its lines only
    EXPECT_EQ(net.resolve_element("x2.r1").get().model, "rm");
    ElementParams ep = net.resolve_element("r9").get();
    EXPECT_EQ(ep.model, "rm");
    EXPECT_TRUE(any_holds(ep.caveats, "no `.model rm` card is visible")) << joined(ep.caveats);
    EXPECT_EQ(value_of(param(ep, "r")), 0.004);
    ep = net.resolve_element("r8").get();
    EXPECT_EQ(value_of(param(ep, "r")), 2000.0);
    EXPECT_EQ(value_of(param(ep, "tc1")), 0.004);
    EXPECT_EQ(value_of(param(ep, "tc2")), 1e-5);
    EXPECT_TRUE(caveats_hold(param(ep, "r"), "no place")) << joined(param(ep, "r").caveats);
    r = param_of(net, "rt", "r");
    EXPECT_EQ(value_of(r), 30.0);
    EXPECT_TRUE(caveats_hold(r, "more than one temperature")) << joined(r.caveats);
}

// A chain lists every step, also when there are hundreds: a sum of 600
// parameters (as 30 sums of 20: an expression has a limit of depth).
TEST(GoldenCaveats, ALongChainIsWhole) {
    string text = "* t\n";
    for (int p = 0; p < 600; ++p)
        text += ".param p" + std::to_string(p) + "=1\n";
    std::vector<string> qs;
    for (int q = 0; q < 30; ++q) {
        std::vector<string> terms;
        for (int j = 0; j < 20; ++j)
            terms.push_back("p" + std::to_string(20 * q + j));
        text += ".param q" + std::to_string(q) + "='" + joined(terms, "+") + "'\n";
        qs.push_back("q" + std::to_string(q));
    }
    text += ".param sum='" + joined(qs, "+") + "'\nrs 1 0 sum\n";
    TempFolder folder;
    Net net = load_text(folder, "long_chain", text);
    const Resolved r = param_of(net, "rs", "r");
    EXPECT_EQ(value_of(r), 600.0);
    // the line, `sum`, 30 `q`, 600 `p`: each once
    EXPECT_EQ(r.chain.size(), 632u);
}

// Small rules of the answers: a value out of range after the element
// `scale=` or in a PWL has no number; a long expression that does not parse
// is quoted in part; the function of a source with a DC value says that
// `.op` uses the DC value; an `.alter` `.param` at the top level gives no
// caveat on a definition below the top level that wins under LOCAL; an
// undefined name says that HSPICE rejects the deck (golden
// `pe_scope_global`).
TEST(GoldenCaveats, AnswerDetails) {
    const string long_text = chain_of("q", 400, "+(");
    TempFolder folder;
    Net net = load_text(folder, "details",
                        "* t\nv1 1 0 1\nr1 1 0 1e300 scale=1e10\nv2 2 0 PWL(0 -1e308 1n 1e308) "
                        "TD=-0.5n\nr3 1 0 '" +
                            long_text + "'\nv4 4 0 DC 1 SIN(0 1 1meg)\n.end\n");
    EXPECT_TRUE(contains(unresolved(param_of(net, "r1", "r")), "out of the range"));
    EXPECT_TRUE(contains(unresolved(param_of(net, "v2", "dc")), "out of the range"));
    string why = unresolved(param_of(net, "r3", "r"));
    EXPECT_TRUE(why.size() < 400 && contains(why, "…")) << why;
    const ElementParams ep = net.resolve_element("v4").get();
    EXPECT_EQ(value_of(param(ep, "dc")), 1.0);
    EXPECT_TRUE(contains(unresolved(param(ep, "sin")), "DC value of the line"));
    for (const auto& [mode, alter] :
         std::vector<std::pair<string, bool>>{{"local", false}, {"global", true}}) {
        Net run = load_text(folder, "alter_" + mode,
                            "* t\n.option parhier=" + mode +
                                "\nv1 1 0 1\n"
                                ".subckt c a b\n.param a=2\nr1 a b a\n.ends\nx1 1 0 c\n.op\n"
                                ".alter\n.param a=3\n.end\n");
        const Resolved r = param_of(run, "x1.r1", "r");
        EXPECT_EQ(value_of(r), 2.0);
        EXPECT_EQ(caveats_hold(r, ".alter #1"), alter) << mode << ": " << joined(r.caveats);
    }
    why = unresolved(param_of(golden("pe_scope_global"), "x1.r1", "r"));
    EXPECT_TRUE(contains(why, "`b`") && contains(why, "rejects")) << why;
    // a function that only the calling subckt defines, called in the body of
    // a top-level function (golden `func_body_undef_global`)
    why = unresolved(param_of(golden("func_body_undef_global"), "x1.r1", "r"));
    EXPECT_TRUE(contains(why, "`hq`") && contains(why, "rejects")) << why;
    // the name `h` (golden `func_nested_global`): HSPICE reads `h(...)` as
    // an output variable, so the reason hedges
    why = unresolved(param_of(golden("func_nested_global"), "x1.r1", "r"));
    EXPECT_TRUE(contains(why, "`h`") &&
                contains(why, "rejects this deck or reads the name as an output variable"))
        << why;
    // an overflow names the numbers in short form
    net =
        load_text(folder, "overflow", "* t\n.param big=1e308\nv1 1 0 1\nr1 1 0 'big*big'\n.end\n");
    why = unresolved(param_of(net, "r1", "r"));
    EXPECT_TRUE(why.size() < 100 && contains(why, "1e308")) << why;
}
