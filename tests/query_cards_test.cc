// `resolve_model`: the `.model` card of an element on its instance path, and
// its parameters evaluated where the card is defined. (selector_test.cc
// checks the choice of the bin.)
#include <gtest/gtest.h>

#include <string>
#include <tuple>
#include <vector>

#include "query_kit.h"

using namespace query_kit;
using std::string;

namespace {

// A PDK library in the macro-model style: corner sections set global
// variations and load one core section, whose wrapper subckt passes its size
// to binned cards inside it, next to two parasitic capacitors and the MOSFET
// itself.
const char* const kPdk =
    "* pdk\n"
    ".lib tt\n.param dvth_g=0 du0_g=1.0\n.lib 'pdk.lib' mos_core\n.endl tt\n"
    ".lib ff\n.param dvth_g=-0.03 du0_g=1.1\n.lib 'pdk.lib' mos_core\n.endl ff\n"
    ".lib mos_core\n"
    ".subckt nch_mac d g s b l=100n w=1u nf=1 sa=0.2u\n"
    ".param dvth_l='5e-9/l'\n"
    ".param cgd_par='0.2f*w/1u'\n"
    ".model nch.1 nmos level=54 lmin=20n lmax=200n wmin=0.1u wmax=5u\n"
    "+ vth0='0.35+dvth_g+dvth_l' u0='0.03*du0_g' tox=1.2n\n"
    ".model nch.2 nmos level=54 lmin=200n lmax=2u wmin=0.1u wmax=5u\n"
    "+ vth0='0.40+dvth_g' u0='0.03*du0_g' tox=1.2n\n"
    "M0 d g s b nch l=l w=w nf=nf sa=sa delvto='dvth_l*0.1'\n"
    "Cgd d g cgd_par\n"
    ".ends nch_mac\n"
    ".endl mos_core\n";

// A circuit that uses the library, corner `tt`
const char* const kTop = "* circuit\n.lib 'pdk.lib' tt\n.param wp=2u\n"
                         ".subckt amp in out\nX1 out in 0 0 nch_mac l=60n w=wp nf=2\nX2 out in 0 "
                         "0 nch_mac l=500n w=1u\n"
                         ".ends amp\nXamp in out amp\nV1 in 0 1\n.end\n";

// The value of the item `name` of `m`
double value(const ModelParams& m, const string& name) {
    const Resolved& p = named(m.params.items, name);
    EXPECT_TRUE(p.has_value) << name << " has no value: " << p.unresolved;
    return p.value;
}

ModelParams all(const Net& net, const string& path) { return net.resolve_model(path, {}).get(); }

// The items named `name` of `m`
std::vector<Resolved> items_named(const ModelParams& m, const string& name) {
    std::vector<Resolved> found;
    for (const Resolved& p : m.params.items) {
        if (p.name == name) found.push_back(p);
    }
    return found;
}

// A step of `chain` of `kind` named `name` passes `also`
template <class Also>
bool has_step(const std::vector<ChainStep>& chain, StepKind kind, const string& name, Also also) {
    for (const ChainStep& s : chain) {
        if (s.kind == kind && s.name == name && also(s)) return true;
    }
    return false;
}

string write_macro(const TempFolder& folder, const string& dir) {
    return write_deck(folder, dir, {{"top.sp", kTop}, {"pdk.lib", kPdk}});
}

} // namespace

TEST(Cards, MacroModelPerInstanceAndCorner) {
    TempFolder folder;
    const string main = write_macro(folder, "macro");
    Net net = load(main);
    const ModelParams m = all(net, "xamp.x1.m0");
    ASSERT_TRUE(m.has_card);
    const ModelCard& card = m.card;
    EXPECT_EQ(std::tie(card.name, card.type), std::make_tuple("nch.1", "nmos"));
    EXPECT_EQ(std::tie(card.def, card.scope), std::make_tuple("nch_mac", "xamp.x1"));
    EXPECT_TRUE(ends_with(card.loc.file, "pdk.lib"));
    EXPECT_EQ(card.params_total, 8u);
    EXPECT_EQ(m.params.total, 8u);
    EXPECT_EQ(std::tie(m.kind, m.model), std::make_tuple("mosfet", "nch"));
    // L=60n from the X line, so dvth_l = 5e-9/60e-9
    EXPECT_TRUE(close(value(m, "vth0"), 0.35 + 5e-9 / 60e-9));
    EXPECT_TRUE(close(value(m, "u0"), 0.03));
    EXPECT_TRUE(close(value(m, "tox"), 1.2e-9));
    EXPECT_TRUE(close(value(m, "lmax"), 200e-9));
    // the chain: the card's item, then the names it uses, where each is
    // defined
    const std::vector<ChainStep> chain = named(m.params.items, "vth0").chain;
    ASSERT_FALSE(chain.empty());
    EXPECT_EQ(chain[0].kind, StepKind::ModelParam);
    EXPECT_EQ(chain[0].scope, "xamp.x1");
    EXPECT_EQ(chain[0].text, "0.35+dvth_g+dvth_l");
    EXPECT_TRUE(has_step(chain, StepKind::GlobalParam, "dvth_g",
                         [](const ChainStep& s) { return s.has_value && s.value == 0.0; }));
    EXPECT_TRUE(has_step(chain, StepKind::LocalParam, "dvth_l",
                         [](const ChainStep& s) { return s.scope == "xamp.x1"; }));
    EXPECT_TRUE(has_step(chain, StepKind::InstanceOverride, "l",
                         [](const ChainStep& s) { return s.text == "60n"; }));
    // the bin: L, and W per finger (2u / 2)
    ASSERT_TRUE(m.has_selection);
    const BinChoice& sel = m.selection;
    EXPECT_EQ(sel.by, "bin");
    EXPECT_EQ(sel.bins_passed, 0u);
    EXPECT_EQ(opt(sel.has_size, sel.l), 60e-9);
    EXPECT_EQ(opt(sel.has_size, sel.w), 2e-6);
    EXPECT_EQ(opt(sel.has_size, sel.nf), 2.0);
    std::vector<std::tuple<string, double, double, double>> ranges;
    for (const BinRange& r : sel.ranges)
        ranges.emplace_back(r.name, r.value, r.min, r.max);
    EXPECT_EQ(ranges, (std::vector<std::tuple<string, double, double, double>>{
                          {"l", 60e-9, 20e-9, 200e-9}, {"w", 1e-6, 0.1e-6, 5e-6}}));
    EXPECT_TRUE(any_holds(m.caveats, "evaluated where the card is defined"));
    EXPECT_TRUE(any_holds(m.caveats, "values written on the card"));
    // the card kit confirmed the scope rule (`c_mac_*`): no "not probed"
    EXPECT_FALSE(any_holds(m.caveats, "not probed")) << joined(m.caveats);
    // the other instance: L=500n takes the second bin
    const ModelParams m2 = all(net, "xamp.x2.m0");
    EXPECT_TRUE(m2.has_card);
    EXPECT_EQ(std::tie(m2.card.name, m2.card.scope), std::make_tuple("nch.2", "xamp.x2"));
    EXPECT_TRUE(m2.has_selection);
    EXPECT_EQ(m2.selection.bins_passed, 1u);
    EXPECT_TRUE(close(value(m2, "vth0"), 0.40));
    // another corner, with the same circuit
    LoadOptions corner = options_for(main);
    corner.lib_overrides.push_back({"pdk.lib", "tt", "ff"});
    Net ff = load(corner);
    const ModelParams f = ff.resolve_model("xamp.x1.m0", {"vth0", "u0"}).get();
    EXPECT_TRUE(close(value(f, "vth0"), 0.35 - 0.03 + 5e-9 / 60e-9));
    EXPECT_TRUE(close(value(f, "u0"), 0.03 * 1.1));
    const ModelParams f2 = ff.resolve_model("xamp.x2.m0", {"vth0"}).get();
    EXPECT_TRUE(close(value(f2, "vth0"), 0.40 - 0.03));
}

TEST(Cards, NamesAndPages) {
    TempFolder folder;
    Net net = load(write_macro(folder, "names"));
    // the names asked for, in that order, each once, in any letter case; one
    // that the card does not set has no value
    const ModelParams m =
        net.resolve_model("xamp.x1.m0", {"TOX", "nosuch", "vth0", "tox", " "}).get();
    EXPECT_EQ(names_of(m.params.items), (std::vector<string>{"tox", "nosuch", "vth0"}));
    EXPECT_EQ(m.params.total, 3u);
    const Resolved& missing = named(m.params.items, "nosuch");
    EXPECT_TRUE(!missing.has_value && missing.chain.empty());
    EXPECT_TRUE(contains(missing.unresolved, "the card does not set `nosuch`"));
    // pages of all the items, in card order
    const ModelParams first = net.resolve_model("xamp.x1.m0", {}, page_of_size(3)).get();
    EXPECT_EQ(names_of(first.params.items), (std::vector<string>{"level", "lmin", "lmax"}));
    EXPECT_EQ(first.params.total, 8u);
    EXPECT_EQ(opt(first.params.has_next, first.params.next_cursor), "3");
    const ModelParams last = net.resolve_model("xamp.x1.m0", {}, page_after(50, "6")).get();
    EXPECT_EQ(names_of(last.params.items), (std::vector<string>{"u0", "tox"}));
    EXPECT_FALSE(last.params.has_next);
    // only the total
    const ModelParams none = net.resolve_model("xamp.x1.m0", {}, page_of_size(0)).get();
    EXPECT_TRUE(none.params.items.empty() && none.params.total == 8);
    EXPECT_TRUE(net.resolve_model("xamp.x1.m0", {}, page_after(5, "x"))
                    .failed_with(QueryError::Kind::BadArgument));
}

TEST(Cards, TopLevelCardScope) {
    // a top-level card reads the top-level parameters, also from a MOSFET in
    // a subckt that defines the same name (as the bin limits do: decks
    // `q_limits_nested_*`, `q_limits_notop_local`)
    const string body = ".param dv=0.01\n"
                        ".model n nmos level=54 vth0='0.3+dv' k1='kk*2' u0=0.02\n"
                        ".subckt cell d g dv=0.5 kk=0.25\nM1 d g 0 0 n l=1u w=1u\n.ends cell\n"
                        "X1 d g cell\nM2 d g 0 0 n l=1u w=1u\nV1 d 0 1\n.end\n";
    TempFolder folder;
    for (const auto& [mode, option] : std::vector<std::pair<string, string>>{
             {"global", ""}, {"local", ".option parhier=local\n"}}) {
        Net net = load_text(folder, "top_" + mode, "* t\n" + option + body);
        const ModelParams m = all(net, "x1.m1");
        EXPECT_EQ(std::tie(m.card.scope, m.card.def), std::make_tuple("", "(top level)"));
        EXPECT_EQ(m.selection.by, "exact");
        EXPECT_TRUE(close(value(m, "vth0"), 0.31)) << mode;
        EXPECT_TRUE(close(value(m, "u0"), 0.02));
        // `kk` is defined below the card only: no value where the card is
        // defined (HSPICE stops on such a deck: card kit `c_top_card_notop`)
        const Resolved& k1 = named(m.params.items, "k1");
        EXPECT_FALSE(k1.has_value) << mode;
        EXPECT_TRUE(contains(k1.unresolved, "`kk` is not defined"));
        EXPECT_TRUE(k1.caveats.empty()) << mode << ": " << joined(k1.caveats);
        // under LOCAL the subckt's `dv` is nearer to the MOSFET, and HSPICE
        // still uses the top-level `dv` (card kit `c_top_card_local`)
        const Resolved& vth0 = named(m.params.items, "vth0");
        EXPECT_TRUE(vth0.caveats.empty()) << mode << ": " << joined(vth0.caveats);
        // the top-level MOSFET: no level below the card
        const ModelParams top = all(net, "m2");
        EXPECT_TRUE(close(value(top, "vth0"), 0.31));
        EXPECT_TRUE(named(top.params.items, "k1").caveats.empty());
    }
}

TEST(Cards, OtherElements) {
    TempFolder folder;
    Net net = load_text(folder, "others",
                        "* t\n.param k=2\n"
                        ".model rmod r tc1r='0.001*k'\n.model dmod d is='1e-14*k' n=1.1\n"
                        ".model qmod npn bf='100*k'\n.model cmod c\n"
                        "R1 a 0 rmod 2k\nD1 a 0 dmod\nQ1 c b 0 qmod\nC1 a 0 cmod 1p\n"
                        "R2 a 0 1k\nV1 a 0 1\nX1 a b cell\n.subckt cell a b\nR3 a b 1k\n.ends\n"
                        ".end\n");
    const ModelParams r = all(net, "r1");
    EXPECT_EQ(r.card.type, "r");
    EXPECT_EQ(r.kind, "resistor");
    EXPECT_FALSE(r.has_selection);
    EXPECT_TRUE(close(value(r, "tc1r"), 0.002));
    const ModelParams d = all(net, "d1");
    EXPECT_TRUE(close(value(d, "is"), 2e-14) && close(value(d, "n"), 1.1));
    const ModelParams q = all(net, "q1");
    EXPECT_EQ(q.kind, "bjt");
    EXPECT_TRUE(close(value(q, "bf"), 200.0));
    const ModelParams c = all(net, "c1");
    EXPECT_TRUE(c.has_card);
    EXPECT_EQ(c.card.params_total, 0u);
    EXPECT_EQ(c.params.total, 0u);
    // the model as the only word after the nodes, with L and W: the wire
    // model, as `element_info` reads the line (golden `res_model`)
    Net wire = load_text(
        folder, "others_wire",
        "* t\n.param rs=50\n.model rw r rsh='rs*2'\nR1 a 0 rw l=10u w=1u\nV1 a 0 1\n.end\n");
    EXPECT_EQ(wire.element_info("r1").get().model, "rw");
    const ModelParams w = all(wire, "r1");
    EXPECT_EQ(w.card.name, "rw");
    EXPECT_TRUE(close(value(w, "rsh"), 100.0));
    // elements with no card
    for (const auto& [path, why] : std::vector<std::pair<string, string>>{
             {"r2", "`r2` has no model: a word after the nodes"},
             {"x1.r3", "`x1.r3` has no model"},
             {"v1", "`v1` is a vsource: it has no model card"},
             {"x1", "`x1` is a subckt instance"},
             {"", "the path is empty: it names the root, not an element"}}) {
        const QueryError e = net.resolve_model(path, {}).err();
        EXPECT_EQ(e.kind, QueryError::Kind::BadArgument) << path;
        EXPECT_TRUE(contains(e.message, why)) << e.message;
    }
    EXPECT_TRUE(net.resolve_model("nosuch", {}).failed_with(QueryError::Kind::NotFound));
}

TEST(Cards, CardAlongTheInstancePath) {
    // `leaf` is a top-level subckt, and `mid` calls it: the R line sees the
    // top-level card, and the instance path has `mid`'s card nearer
    TempFolder folder;
    Net net = load_text(folder, "dynamic",
                        "* t\n.model rmod r tc1r=1\n.subckt leaf a b\nR1 a b rmod 1k\n.ends\n"
                        ".subckt mid a b\n.model rmod r tc1r=2\nX1 a b leaf\n.ends\n"
                        "X1 a 0 mid\nX2 a 0 leaf\nV1 a 0 1\n.end\n");
    const ModelParams under_mid = all(net, "x1.x1.r1");
    EXPECT_EQ(under_mid.card.def, "mid");
    EXPECT_TRUE(close(value(under_mid, "tc1r"), 2.0));
    // HSPICE takes the card on the instance path for an R line (card kit
    // `c_r_dynamic`): no caveat
    EXPECT_FALSE(any_holds(under_mid.caveats, "looked up along the instance path"));
    const ModelParams at_top = all(net, "x2.r1");
    EXPECT_EQ(at_top.card.def, "(top level)");
    EXPECT_TRUE(close(value(at_top, "tc1r"), 1.0));
    EXPECT_FALSE(any_holds(at_top.caveats, "looked up along the instance path"));
}

// The caveat is for a card of a caller. A card in a branch of the
// definition of the line is not one.
TEST(Cards, CardOfACallerAndOfABranch) {
    TempFolder folder;
    Net net = load_text(folder, "branch_card",
                        "* t\n.model dm d is=1\n"
                        ".subckt leaf a b\nD1 a b dm\n.ends\n"
                        ".subckt mid a b\n.model dm d is=2\nX1 a b leaf\n.ends\n"
                        ".subckt own a b\n.if (1)\n.model dm d is=3\n.endif\nD1 a b dm\n.ends\n"
                        "X1 a 0 mid\nX2 a 0 own\nV1 a 0 1\n.end\n");
    const ModelParams caller = all(net, "x1.x1.d1");
    EXPECT_TRUE(close(value(caller, "is"), 2.0));
    EXPECT_TRUE(any_holds(caller.caveats, "looked up along the instance path"));
    const ModelParams branch = all(net, "x2.d1");
    EXPECT_TRUE(close(value(branch, "is"), 3.0));
    EXPECT_FALSE(any_holds(branch.caveats, "looked up along the instance path"));
}

TEST(Cards, NoCard) {
    TempFolder folder;
    Net net = load_text(folder, "no_card",
                        "* t\n"
                        ".model b.1 nmos level=54 lmin=0 lmax=1e-6 wmin=0 wmax=1e-6\n"
                        ".model b.2 nmos level=54 lmin=1e-6 lmax=1 wmin=0 wmax=1e-6\n"
                        ".model h.1 nmos level=54 lmin=0 lmax=1\n"
                        ".model dio d\n"
                        "M1 d g 0 0 none l=1u w=1u\nM2 d g 0 0 b l=1u w=4u nf=2\n"
                        "M3 d g 0 0 h l=1u w=1u\nM4 d g 0 0 dio l=1u w=1u\nM5 d g 0 0 b l=1u "
                        "w=1u m=0\nM6 d g 0 0 b l=0 w=1u\nM7 d g 0 0 b l=20 w=1u\n"
                        "V1 d 0 1\n.end\n");
    auto why = [&](const string& path) {
        const ModelParams m = all(net, path);
        EXPECT_TRUE(!m.has_card && m.params.items.empty()) << path;
        return m.unresolved;
    };
    EXPECT_TRUE(starts_with(why("m1"), "no NMOS or PMOS card `none`"));
    EXPECT_EQ(why("m2"),
              "none of the 2 bins `b.N` holds L=1e-6, W=4e-6 (the bins compare W/NF = 2e-6)");
    EXPECT_EQ(all(net, "m2").selection.bins_passed, 2u);
    EXPECT_TRUE(contains(why("m3"), "must set LMIN, LMAX, WMIN and WMAX"));
    // a diode card does not serve an M line
    EXPECT_TRUE(starts_with(why("m4"), "no NMOS or PMOS card `dio`"));
    EXPECT_EQ(why("m5"), "M=0: HSPICE stops at this size");
    EXPECT_EQ(why("m6"), "L=0: HSPICE stops at this size");
    EXPECT_FALSE(all(net, "m6").selection.has_size);
    EXPECT_EQ(why("m7"), "none of the 2 bins `b.N` holds L=20, W=1e-6");
}

TEST(Cards, CaveatsOfACard) {
    TempFolder folder;
    Net net = load_text(folder, "caveats",
                        "* t\n.option scalm=2\n"
                        ".model n nmos level=54 vth0=0.3 vth0=0.4 u0='0.01*agauss(1,0.1,3)'\n"
                        "M1 d g 0 0 n l=1u w=1u\nV1 d 0 1\n.op\n.alter\n.model n nmos level=54 "
                        "vth0=0.5\n.end\n");
    ModelParams m = all(net, "m1");
    // a key twice: both items, and HSPICE uses the last one (card kit deck
    // `c_dup_key`), so the first one has no value
    const std::vector<Resolved> vth0 = items_named(m, "vth0");
    ASSERT_EQ(vth0.size(), 2u);
    EXPECT_FALSE(vth0[0].has_value);
    string why = vth0[0].unresolved;
    EXPECT_TRUE(contains(why, "HSPICE uses the last one") && contains(why, "c_dup_key")) << why;
    EXPECT_TRUE(contains(why, "the card sets `vth0` again, on line 3")) << why;
    EXPECT_TRUE(close(vth0[1].value, 0.4));
    EXPECT_TRUE(any_holds(vth0[1].caveats, "the card sets `vth0` 2 times (lines 3, 3)"));
    EXPECT_TRUE(any_holds(vth0[1].caveats, "HSPICE uses the last one"));
    // a statistical function directly in a card: HSPICE rejects it (card kit
    // deck `c_stat_direct`), so it has no value
    const Resolved& u0 = named(m.params.items, "u0");
    EXPECT_FALSE(u0.has_value);
    why = u0.unresolved;
    EXPECT_TRUE(contains(why, "cannot be defined in expressions directly")) << why;
    EXPECT_TRUE(contains(why, "c_stat_direct")) << why;
    EXPECT_TRUE(any_holds(m.caveats, "`.option scalm` is 2"));
    EXPECT_TRUE(any_holds(m.caveats, "defines the card `n` again"));
    // an `.if` block in the definition of the card: the card of the branch
    // taken, as the elaboration reads it
    net = load_text(folder, "caveats_if",
                    "* t\n.param s=1\n.if (s==1)\n.model n nmos level=54 vth0=0.3\n.else\n"
                    ".model n nmos level=54 vth0=0.7\n.endif\nM1 d g 0 0 n l=1u w=1u\nV1 d 0 "
                    "1\n.end\n");
    m = all(net, "m1");
    EXPECT_EQ(m.card.loc.line, 4u);
    EXPECT_TRUE(close(value(m, "vth0"), 0.3));
    EXPECT_FALSE(any_holds(m.caveats, "`.if`")) << joined(m.caveats);
}

TEST(Cards, CaveatsOfTheScopeRule) {
    // a limit of a bin that reads a name that the MOSFET's own instance
    // defines too: the known gap, with no "not probed"
    TempFolder folder;
    Net net = load_text(folder, "limit_below",
                        "* t\n.option parhier=local\n.param lo=0.1u\n"
                        ".model n.1 nmos level=54 lmin=lo lmax=2u wmin=0.1u wmax=5u vth0=0.3\n"
                        ".subckt cell d g lo=0.2u\nM1 d g 0 0 n l=1u w=1u\n.ends cell\n"
                        "X1 d g cell\nV1 d 0 1\n.end\n");
    ModelParams m = all(net, "x1.m1");
    const Resolved lmin = named(m.params.items, "lmin");
    EXPECT_TRUE(close(lmin.value, 0.1e-6));
    EXPECT_TRUE(any_holds(lmin.caveats, "`lo` is also defined below the card, in `x1`"));
    EXPECT_TRUE(any_holds(lmin.caveats, "known gap"));
    EXPECT_FALSE(any_holds(lmin.caveats, "not probed")) << joined(lmin.caveats);
    EXPECT_TRUE(named(m.params.items, "vth0").caveats.empty());
    // the card of an R line along the instance path (card kit
    // `c_r_dynamic`): no "not probed" caveat for an R line
    net =
        load_text(folder, "r_dynamic",
                  "* t\n.model rm r rsh=200\n.subckt leaf a b\nR1 a b rm l=10u w=1u\n.ends leaf\n"
                  ".subckt mid a b\n.model rm r rsh=300\nX1 a b leaf\n.ends mid\nX1 a 0 mid\nVa a "
                  "0 1\n.end\n");
    m = all(net, "x1.x1.r1");
    EXPECT_EQ(m.card.scope, "x1");
    EXPECT_TRUE(close(value(m, "rsh"), 300.0));
    EXPECT_FALSE(any_holds(m.caveats, "not probed")) << joined(m.caveats);
    // a diode keeps it: not probed for a diode
    net = load_text(folder, "d_dynamic",
                    "* t\n.model dm d is=1e-14\n.subckt leaf a b\nD1 a b dm\n.ends leaf\n"
                    ".subckt mid a b\n.model dm d is=4e-14\nX1 a b leaf\n.ends mid\nX1 a 0 "
                    "mid\nVa a 0 1\n.end\n");
    m = all(net, "x1.x1.d1");
    EXPECT_TRUE(any_holds(m.caveats, "for a diode this was not probed")) << joined(m.caveats);
}

TEST(Cards, LimitTwiceAndStatThroughParam) {
    // a limit of a bin set twice: both items keep their values, and the
    // first one is the limit (deck `mdl_dup_keys`)
    TempFolder folder;
    Net net = load_text(folder, "limit_twice",
                        "* t\n.param sig='0.01*agauss(1,0.1,3)'\n"
                        ".model n.1 nmos level=54 lmin=0.1u lmin=0.5u lmax=2u wmin=0.1u wmax=5u "
                        "u0=sig\n"
                        "M1 d g 0 0 n l=1u w=1u\nV1 d 0 1\n.end\n");
    const ModelParams m = all(net, "m1");
    const std::vector<Resolved> lmin = items_named(m, "lmin");
    ASSERT_EQ(lmin.size(), 2u);
    EXPECT_TRUE(close(lmin[0].value, 0.1e-6));
    EXPECT_TRUE(close(lmin[1].value, 0.5e-6));
    for (const Resolved& p : lmin) {
        EXPECT_TRUE(any_holds(p.caveats, "the first one for a limit of a bin"));
    }
    // a statistical function through a `.param` gives its nominal value
    // (card kit deck `c_stat_param`)
    const Resolved& u0 = named(m.params.items, "u0");
    EXPECT_TRUE(close(u0.value, 0.01));
    EXPECT_TRUE(any_holds(u0.caveats, "nominal value"));
}

TEST(Cards, CardOfABareLibrary) {
    // a library cell as the root (`top`): its defaults are the scope
    TempFolder folder;
    const string main =
        write_deck(folder, "bare",
                   {{"lib.sp", "* lib\n.param dvth_g=0.02\n.subckt nch_mac d g s b l=100n w=1u\n"
                               ".param dvth_l='5e-9/l'\n"
                               ".model nch.1 nmos level=54 lmin=20n lmax=2u wmin=0.1u wmax=5u "
                               "vth0='0.35+dvth_g+dvth_l'\n"
                               "M0 d g s b nch l=l w=w\n.ends nch_mac\n"}});
    Net net = load_top(main, "nch_mac");
    const ModelParams m = all(net, "m0");
    EXPECT_EQ(m.card.scope, "(nch_mac)");
    EXPECT_TRUE(close(value(m, "vth0"), 0.35 + 0.02 + 0.05));
}
