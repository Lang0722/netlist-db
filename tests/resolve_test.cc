// The queries `resolve_param`, `resolve_element` and `resolve_model` on
// small decks and golden cases. The answers on every deck of the
// repository are checked by answers.py.
#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "query/old/params/resolve_model.h"
#include "query/resolve_element.h"
#include "query/resolve_param.h"
#include "query/session.h"
#include "temp_folder.h"

namespace {

using namespace spice::query;
using std::string;
using std::string_view;

// A loaded deck: `resolve_model` still reads the database of the old
// layer, which loads the files again on first use
struct Deck {
    std::shared_ptr<TempFolder> folder; // of a deck written by the test
    std::unique_ptr<Session> session;
    const old::Database& db() const {
        LoadError error;
        const old::Database* db = session->old_database(error);
        EXPECT_NE(db, nullptr);
        return *db;
    }
};

Deck load_file(const string& path) {
    LoadOptions options;
    options.path = path;
    LoadError error;
    Deck deck;
    deck.session = Session::load(options, error);
    EXPECT_NE(deck.session, nullptr) << error.message;
    return deck;
}

Deck load_text(const string& text) {
    auto folder = std::make_shared<TempFolder>();
    Deck deck = load_file(folder->write("main.sp", text).string());
    deck.folder = std::move(folder);
    return deck;
}

Deck load_golden(const string& name) {
    return load_file(string(SPICE_REPO_DIR) + "/golden/cases/" + name + "/deck.sp");
}

bool contains(string_view text, string_view part) { return text.find(part) != string_view::npos; }

// True when one of `caveats` holds `part`
bool has_caveat(const std::vector<string>& caveats, string_view part) {
    for (const string& caveat : caveats) {
        if (contains(caveat, part)) return true;
    }
    return false;
}

// True when `value` is `expected` up to the rounding of a few operations
bool close(double value, double expected) {
    return std::fabs(value - expected) <= 1e-12 * std::fabs(expected);
}

// The answer of `resolve_param` (it must have one)
Resolved param(const Deck& deck, string_view scope_path, string_view name) {
    Resolved answer;
    QueryError error;
    EXPECT_TRUE(resolve_param(*deck.session, scope_path, name, answer, error));
    return answer;
}

// The error of `resolve_param` (it must fail)
QueryError param_error(const Deck& deck, string_view scope_path, string_view name) {
    Resolved answer;
    QueryError error;
    EXPECT_FALSE(resolve_param(*deck.session, scope_path, name, answer, error));
    return error;
}

// The answer of `resolve_element` (it must have one)
ElementParams element(const Deck& deck, string_view path) {
    ElementParams answer;
    QueryError error;
    EXPECT_TRUE(resolve_element(*deck.session, path, answer, error));
    return answer;
}

// The error of `resolve_element` (it must fail)
QueryError element_error(const Deck& deck, string_view path) {
    ElementParams answer;
    QueryError error;
    EXPECT_FALSE(resolve_element(*deck.session, path, answer, error));
    return error;
}

// The parameter `name` among `params` (there must be one)
Resolved named(const std::vector<Resolved>& params, string_view name) {
    for (const Resolved& param : params) {
        if (param.name == name) return param;
    }
    ADD_FAILURE() << "no parameter `" << name << "`";
    return {};
}
Resolved named(const ElementParams& answer, string_view name) {
    return named(answer.params, name);
}

// The answer of `resolve_model` for the items `names` of the card, on one
// page (it must have one)
ModelParams model(const Deck& deck, string_view path,
                  const std::vector<string>& names = {}) {
    ModelParams answer;
    QueryError error;
    Page page;
    page.limit = 1000;
    EXPECT_TRUE(old::resolve_model(deck.db(), path, names, page, answer, error));
    return answer;
}

// The message of the error of `resolve_model` (it must fail with a bad
// argument)
string model_error(const Deck& deck, string_view path) {
    ModelParams answer;
    QueryError error;
    EXPECT_FALSE(old::resolve_model(deck.db(), path, {}, Page{}, answer, error));
    EXPECT_EQ(error.kind, QueryError::Kind::BadArgument);
    return error.message;
}

// The value of the R line at `path` (it must have one)
double r_value(const Deck& deck, string_view path) {
    const Resolved r = named(element(deck, path), "r");
    EXPECT_TRUE(r.has_value);
    return r.value;
}

// The names of `params`, in order, with a blank between
string names(const std::vector<Resolved>& params) {
    string out;
    for (const Resolved& param : params) {
        if (!out.empty()) out += ' ';
        out += param.name;
    }
    return out;
}
string names(const ElementParams& answer) { return names(answer.params); }

const char* const kCellDeck =
    "* a cell with a default, a body parameter and three instances\n"
    ".option parhier=local\n"
    ".param a=1 width=4u\n"
    ".subckt cell p n a=2\n"
    ".param ten='a*10'\n"
    "r1 p n 'ten'\n"
    ".ends\n"
    "x1 in out cell a=3\n"
    "x2 in out cell\n"
    "x3 in out nocell a=1\n"
    "r9 in out 1k\n";

const char* const kCaveatDeck =
    "* values that HSPICE changes after they are read\n"
    ".param a=1\n"
    ".option scale=0.5\n"
    ".temp 50\n"
    ".subckt cell p n\n"
    "r1 p n 10 tc1=0.01\n"
    "r2 p n 2k m=0\n"
    "m1 p n n n nch w=4u l=1u\n"
    ".ends\n"
    "x1 in out cell\n"
    "v1 in 0 dc 'a' ac 2 90 pulse(0.5 1 0 1n 1n 5n 10n)\n"
    "v2 out 0 1\n"
    ".model nch nmos level=1\n"
    ".dc v1 0 1 0.1\n"
    ".alter\n"
    ".param a=7\n"
    ".end\n";

const char* const kCardDeck =
    "* cards and bins at the top level, and cards inside a cell\n"
    ".option parhier=local\n"
    ".param edge=1u vt=0.4\n"
    ".model nch.1 nmos level=54 lmin=0 lmax='edge' wmin=0 wmax=10u vth0='vt'\n"
    ".model nch.2 nmos level=54 lmin='edge' lmax=10u wmin=0 wmax=10u vth0=0.5 vth0=0.6\n"
    ".model pch pmos level=54 vth0=-0.4\n"
    ".model nolim.1 nmos level=54 lmin=0 lmax=1u\n"
    ".model rmod r rsh=10\n"
    ".subckt cell d g s b vt=0.7\n"
    ".model pch pmos level=54 vth0='-vt'\n"
    "m1 d g s b pch l=1u w=1u\n"
    "m2 d g s b nch l=2u w=4u nf=2\n"
    ".ends\n"
    "x1 a b c d cell\n"
    "x2 a b c d cell vt=0.9\n"
    "m1 a b c d nch l=0.5u w=1u\n"
    "m2 a b c d nch l=20u w=1u\n"
    "m3 a b c d nolim l=0.5u w=1u\n"
    "m4 a b c d pch l=1u w=1u\n"
    "m5 a b c d nch l=2u w=40u nf=8\n"
    "m6 a b c d nch l=0 w=1u\n"
    "r1 a b rmod l=1u w=1u\n"
    "r2 a b 1k\n"
    "v1 a 0 1\n";

} // namespace

TEST(ResolveParam, ParamIsReadInTheScopeOfTheInstance) {
    const Deck db = load_text(kCellDeck);

    const Resolved top = param(db, "", "a");
    EXPECT_TRUE(top.has_value);
    EXPECT_EQ(top.value, 1);
    ASSERT_EQ(top.chain.size(), 1u);
    EXPECT_EQ(top.chain[0].kind, StepKind::GlobalParam);

    const Resolved overridden = param(db, "x1", "A");
    EXPECT_EQ(overridden.name, "a");
    EXPECT_TRUE(overridden.has_value);
    EXPECT_EQ(overridden.value, 3);
    ASSERT_EQ(overridden.chain.size(), 1u);
    EXPECT_EQ(overridden.chain[0].kind, StepKind::InstanceOverride);
    EXPECT_EQ(overridden.chain[0].scope, "x1");

    const Resolved defaulted = param(db, "x2", "a");
    EXPECT_TRUE(defaulted.has_value);
    EXPECT_EQ(defaulted.value, 2);
    ASSERT_EQ(defaulted.chain.size(), 1u);
    EXPECT_EQ(defaulted.chain[0].kind, StepKind::SubcktDefault);

    // the chain: the body parameter, then the name that its text uses
    const Resolved ten = param(db, "x1", "ten");
    EXPECT_TRUE(ten.has_value);
    EXPECT_EQ(ten.value, 30);
    ASSERT_EQ(ten.chain.size(), 2u);
    EXPECT_EQ(ten.chain[0].kind, StepKind::LocalParam);
    EXPECT_EQ(ten.chain[0].text, "a*10");
    EXPECT_EQ(ten.chain[1].kind, StepKind::InstanceOverride);
    EXPECT_EQ(ten.chain[1].name, "a");
}

TEST(ResolveParam, ParamThatNoScopeDefinesIsNotFound) {
    const Deck db = load_text(kCellDeck);

    const QueryError close_name = param_error(db, "x1", "widt");
    EXPECT_EQ(close_name.kind, QueryError::Kind::NotFound);
    EXPECT_EQ(close_name.message, "no parameter named `widt`; did you mean width?");
    EXPECT_EQ(close_name.suggestions, std::vector<string>{"width"});

    const QueryError far_name = param_error(db, "x1", "zzz");
    EXPECT_EQ(far_name.message, "no parameter named `zzz`");
    EXPECT_TRUE(far_name.suggestions.empty());

    // a body parameter of the cell is not visible at the top level
    EXPECT_EQ(param_error(db, "", "ten").kind, QueryError::Kind::NotFound);
}

TEST(ResolveParam, ScopeOfAParamIsAnInstanceWithADefinition) {
    const Deck db = load_text(kCellDeck);

    const QueryError device = param_error(db, "r9", "a");
    EXPECT_EQ(device.kind, QueryError::Kind::BadArgument);
    EXPECT_TRUE(contains(device.message, "`r9` is a resistor, not a subckt instance"));
    EXPECT_TRUE(contains(param_error(db, "x1.r1", "a").message, "`x1.r1` is a resistor"));

    const QueryError undefined = param_error(db, "x3", "a");
    EXPECT_EQ(undefined.kind, QueryError::Kind::BadArgument);
    EXPECT_TRUE(
        contains(undefined.message, "calls subckt `nocell`, which has no visible definition"));
    EXPECT_TRUE(contains(undefined.message, "it has no scope"));

    EXPECT_EQ(param_error(db, "x7", "a").kind, QueryError::Kind::NotFound);
}

TEST(ResolveElement, ElementPathNamesAnElement) {
    const Deck db = load_text(kCellDeck);

    const QueryError root = element_error(db, "");
    EXPECT_EQ(root.kind, QueryError::Kind::BadArgument);
    EXPECT_EQ(root.message, "the path is empty: it names the root, not an element");

    const QueryError missing = element_error(db, "x1.nope");
    EXPECT_EQ(missing.kind, QueryError::Kind::NotFound);
    EXPECT_EQ(missing.message, "no element named `x1.nope`");

    const ElementParams r1 = element(db, "X1.R1");
    EXPECT_EQ(r1.path, "x1.r1");
    EXPECT_EQ(r1.kind, "resistor");
    EXPECT_TRUE(r1.model.empty());
    EXPECT_EQ(names(r1), "r");
    const Resolved r = named(r1, "r");
    EXPECT_TRUE(r.has_value);
    EXPECT_EQ(r.value, 30);
    ASSERT_EQ(r.chain.size(), 3u);
    EXPECT_EQ(r.chain[0].kind, StepKind::ElementParam);
    EXPECT_EQ(r.chain[0].scope, "x1.r1");
    EXPECT_EQ(r.chain[0].text, "ten");
}

// The overrides of an X line are its parameters; one with no visible
// definition keeps them and says so.
TEST(ResolveElement, ParametersOfAnXLine) {
    const Deck db = load_text(kCellDeck);

    const ElementParams x1 = element(db, "x1");
    EXPECT_EQ(x1.kind, "instance");
    EXPECT_EQ(names(x1), "a");
    EXPECT_EQ(named(x1, "a").value, 3);
    EXPECT_TRUE(x1.caveats.empty());

    EXPECT_TRUE(element(db, "x2").params.empty());

    const ElementParams x3 = element(db, "x3");
    EXPECT_EQ(names(x3), "a");
    EXPECT_TRUE(has_caveat(x3.caveats, "no definition of subckt `nocell` is visible on this path"));
}

// Golden `ovr_scope_local`: the R values that HSPICE prints, among them
// an override whose text names a parameter that the new instance also
// defines (`x2 ... w=5 l='w*3'`: 15, not 12).
TEST(ResolveElement, OverridesAreReadInTheScopeOfTheNewInstance) {
    const Deck db = load_golden("ovr_scope_local");
    EXPECT_EQ(r_value(db, "r5"), 10);
    EXPECT_EQ(r_value(db, "x1.r1"), 6);
    EXPECT_EQ(r_value(db, "x2.r1"), 15);
    EXPECT_EQ(r_value(db, "x3.r3"), 2);
    EXPECT_EQ(r_value(db, "x4.r4"), 15);
    EXPECT_EQ(r_value(db, "x6.r6"), 10);

    const Resolved l = named(element(db, "x2"), "l");
    EXPECT_TRUE(l.has_value);
    EXPECT_EQ(l.value, 15);
    ASSERT_EQ(l.chain.size(), 2u);
    EXPECT_EQ(l.chain[1].kind, StepKind::InstanceOverride);
    EXPECT_EQ(l.chain[1].name, "w");
    EXPECT_EQ(l.chain[1].scope, "x2");
}

// Golden `nested_global`: under parhier=global the highest definition of
// a name wins. An override that it beats keeps its own value, and a
// caveat gives the value that the instance uses.
TEST(ResolveElement, OverrideThatAHigherDefinitionBeats) {
    const Deck db = load_golden("nested_global");
    EXPECT_EQ(r_value(db, "x6.xi.r6"), 3);
    EXPECT_EQ(r_value(db, "x7.xi.r7"), 2);
    EXPECT_EQ(r_value(db, "x8.xi.r8"), 6);
    EXPECT_EQ(r_value(db, "x9.xm.xi.r9"), 4);
    EXPECT_EQ(r_value(db, "x10.xi.r10"), 45);

    const Resolved beaten = named(element(db, "x6.xi"), "p");
    EXPECT_TRUE(beaten.has_value);
    EXPECT_EQ(beaten.value, 5);
    EXPECT_TRUE(has_caveat(beaten.caveats, "HSPICE does not use this override"));
    EXPECT_TRUE(has_caveat(beaten.caveats, "so the instance uses p = 3"));

    const Resolved used = named(element(db, "x6"), "p");
    EXPECT_TRUE(used.has_value);
    EXPECT_EQ(used.value, 3);
    EXPECT_TRUE(used.caveats.empty());
}

// Golden `src_delay_scale`, `elem_scale_cl`: the value of an R, C or L
// line is its own value times its `scale=`.
TEST(ResolveElement, ScaleOfALineMultipliesItsValue) {
    const Deck sources = load_golden("src_delay_scale");
    const Resolved r = named(element(sources, "r6"), "r");
    EXPECT_TRUE(r.has_value);
    EXPECT_EQ(r.value, 2000);
    ASSERT_EQ(r.chain.size(), 2u);
    EXPECT_EQ(r.chain[0].value, 1000);
    EXPECT_EQ(r.chain[1].name, "scale");
    EXPECT_TRUE(
        has_caveat(r.caveats, "the line's `scale=2` multiplies the value as written (1000)"));
    EXPECT_TRUE(named(element(sources, "rl1"), "r").caveats.empty());

    const Deck cl = load_golden("elem_scale_cl");
    EXPECT_TRUE(close(named(element(cl, "c1"), "c").value, 3e-12));
    EXPECT_TRUE(close(named(element(cl, "l1"), "l").value, 3e-9));
}

// Golden `src_delay_scale`, `src_sin_t0`: with no DC value on the line,
// `.op` uses the value of the function at t=0.
TEST(ResolveElement, SourceWithNoDcValueHasItsValueAtT0) {
    const Deck db = load_golden("src_delay_scale");
    const double op_values[] = {1.2, 0.0, 0.5, 0.3, 0.7};
    for (int i = 0; i < 5; ++i) {
        const string path = "v" + std::to_string(i + 1);
        SCOPED_TRACE(path);
        const ElementParams source = element(db, path);
        EXPECT_EQ(source.kind, "vsource");
        ASSERT_EQ(source.params.size(), 2u);
        const Resolved dc = named(source, "dc");
        EXPECT_TRUE(dc.has_value);
        EXPECT_LT(std::fabs(dc.value - op_values[i]), 1e-12);
        EXPECT_TRUE(has_caveat(dc.caveats, "the line has no DC value"));
        // the function itself has no single value
        EXPECT_FALSE(source.params[1].has_value);
        EXPECT_FALSE(source.params[1].unresolved.empty());
    }
    EXPECT_EQ(names(element(db, "v1")), "dc SIN"); // the function as the line writes it
    EXPECT_EQ(names(element(db, "v6")), "dc");
    EXPECT_TRUE(named(element(db, "v6"), "dc").caveats.empty());

    const Deck phase = load_golden("src_sin_t0");
    EXPECT_TRUE(close(named(element(phase, "v1"), "dc").value, 1.2));
    EXPECT_TRUE(close(named(element(phase, "v2"), "dc").value, 0.2));
}

TEST(ResolveElement, ParametersOfASourceWithADcValue) {
    const Deck db = load_text(kCaveatDeck);
    const ElementParams v1 = element(db, "v1");
    EXPECT_EQ(names(v1), "dc pulse ac acphase");
    EXPECT_EQ(named(v1, "dc").value, 1);
    EXPECT_EQ(named(v1, "ac").value, 2);
    EXPECT_EQ(named(v1, "acphase").value, 90);
    const Resolved pulse = named(v1, "pulse");
    EXPECT_FALSE(pulse.has_value);
    EXPECT_TRUE(contains(pulse.unresolved, "a pulse waveform has no single value"));
}

TEST(ResolveElement, CaveatsOfAValue) {
    const Deck db = load_text(kCaveatDeck);

    // TC1 at a temperature other than TNOM: 10 * (1 + 0.01 * 25)
    const Resolved r = named(element(db, "x1.r1"), "r");
    EXPECT_TRUE(r.has_value);
    EXPECT_EQ(r.value, 10);
    EXPECT_TRUE(has_caveat(r.caveats, "TC1/TC2 are set and the temperature is 50 (TNOM 25)"));
    EXPECT_TRUE(has_caveat(r.caveats, "= 12.5 at that temperature"));

    // a multiplier of zero: on the parameter and on the element
    const ElementParams r2 = element(db, "x1.r2");
    EXPECT_TRUE(has_caveat(named(r2, "m").caveats, "HSPICE rejects a multiplier of zero or less"));
    EXPECT_TRUE(has_caveat(r2.caveats, "`r2` has `m=0`"));

    // `.option scale` on the geometry of a device
    const ElementParams m1 = element(db, "x1.m1");
    EXPECT_EQ(m1.kind, "mosfet");
    EXPECT_EQ(m1.model, "nch");
    EXPECT_EQ(names(m1), "w l");
    EXPECT_TRUE(has_caveat(named(m1, "w").caveats, "`.option scale` is set"));
    EXPECT_TRUE(has_caveat(named(m1, "l").caveats, "`.option scale` is set"));

    // a sweep of a source of the top level, and a name that an `.alter`
    // block changes
    const Resolved dc = named(element(db, "v1"), "dc");
    EXPECT_TRUE(has_caveat(dc.caveats, "`v1` is swept by .dc"));
    EXPECT_TRUE(has_caveat(dc.caveats, "`a` is changed by .alter #1"));
    EXPECT_TRUE(named(element(db, "v2"), "dc").caveats.empty());
    EXPECT_TRUE(has_caveat(param(db, "x1", "a").caveats, "`a` is changed by .alter #1"));
}

TEST(ResolveModel, BinOfAMosfet) {
    const Deck db = load_text(kCardDeck);

    // the first bin holds L=0.5u
    const ModelParams first = model(db, "m1");
    EXPECT_EQ(first.kind, "mosfet");
    EXPECT_EQ(first.model, "nch");
    EXPECT_TRUE(first.has_card);
    EXPECT_TRUE(first.unresolved.empty());
    EXPECT_EQ(first.card.name, "nch.1");
    EXPECT_EQ(first.card.type, "nmos");
    EXPECT_EQ(first.card.def, "(top level)");
    EXPECT_TRUE(first.card.scope.empty());
    EXPECT_EQ(first.card.loc.line, 4u);
    EXPECT_EQ(first.card.params_total, 6u);
    EXPECT_TRUE(first.has_selection);
    EXPECT_EQ(first.selection.by, "bin");
    EXPECT_EQ(first.selection.bins_passed, 0u);
    ASSERT_EQ(first.selection.ranges.size(), 2u);
    const BinRange& length = first.selection.ranges[0];
    EXPECT_EQ(length.name, "l");
    EXPECT_TRUE(close(length.value, 0.5e-6));
    EXPECT_EQ(length.min, 0);
    EXPECT_TRUE(close(length.max, 1e-6));
    EXPECT_TRUE(has_caveat(first.caveats, "evaluated where the card is defined"));
    EXPECT_TRUE(has_caveat(first.caveats, "these are the values written on the card"));

    // the second one holds L=2u; its width is the width of one finger
    const ModelParams second = model(db, "m5");
    EXPECT_EQ(second.card.name, "nch.2");
    EXPECT_EQ(second.selection.bins_passed, 1u);
    EXPECT_TRUE(second.selection.has_l);
    EXPECT_TRUE(close(second.selection.l, 2e-6));
    EXPECT_TRUE(second.selection.has_w);
    EXPECT_TRUE(close(second.selection.w, 40e-6));
    EXPECT_TRUE(second.selection.has_nf);
    EXPECT_EQ(second.selection.nf, 8);
    ASSERT_EQ(second.selection.ranges.size(), 2u);
    const BinRange& width = second.selection.ranges[1];
    EXPECT_EQ(width.name, "w");
    EXPECT_TRUE(close(width.value, 5e-6));
    EXPECT_TRUE(close(width.max, 10e-6));
}

TEST(ResolveModel, MosfetWithNoCard) {
    const Deck db = load_text(kCardDeck);

    const ModelParams outside = model(db, "m2");
    EXPECT_FALSE(outside.has_card);
    EXPECT_TRUE(outside.params.items.empty());
    EXPECT_EQ(outside.params.total, 0u);
    EXPECT_EQ(outside.unresolved, "none of the 2 bins `nch.N` holds L=2e-5, W=1e-6");
    EXPECT_TRUE(outside.selection.by.empty());
    EXPECT_EQ(outside.selection.bins_passed, 2u);

    const ModelParams no_limits = model(db, "m3");
    EXPECT_TRUE(contains(no_limits.unresolved, "model `nolim.1` has a `.` in its name"));
    EXPECT_TRUE(contains(no_limits.unresolved, "HSPICE stops at a bin without them"));

    const ModelParams no_length = model(db, "m6");
    EXPECT_EQ(no_length.unresolved, "L=0: HSPICE stops at this size");
    EXPECT_TRUE(no_length.selection.has_l);
    EXPECT_EQ(no_length.selection.l, 0);
}

// The nearest card on the instance path is the card, and its items are
// evaluated in the instance that holds it.
TEST(ResolveModel, CardIsLookedUpAlongThePath) {
    const Deck db = load_text(kCardDeck);

    const ModelParams top = model(db, "m4");
    EXPECT_EQ(top.selection.by, "exact");
    EXPECT_EQ(top.card.def, "(top level)");
    EXPECT_EQ(named(top.params.items, "vth0").value, -0.4);

    const ModelParams inside = model(db, "x1.m1");
    EXPECT_EQ(inside.card.name, "pch");
    EXPECT_EQ(inside.card.def, "cell");
    EXPECT_EQ(inside.card.scope, "x1");
    const Resolved vth0 = named(inside.params.items, "vth0");
    EXPECT_TRUE(vth0.has_value);
    EXPECT_EQ(vth0.value, -0.7);
    ASSERT_EQ(vth0.chain.size(), 2u);
    EXPECT_EQ(vth0.chain[0].kind, StepKind::ModelParam);
    EXPECT_EQ(vth0.chain[0].scope, "x1");
    EXPECT_EQ(vth0.chain[0].text, "-vt");
    EXPECT_EQ(vth0.chain[1].kind, StepKind::SubcktDefault);
    EXPECT_EQ(named(model(db, "x2.m1").params.items, "vth0").value, -0.9);

    // the cell has no bin of `nch`: the bins of the top level serve it
    const ModelParams bin = model(db, "x1.m2");
    EXPECT_EQ(bin.card.name, "nch.2");
    EXPECT_TRUE(bin.card.scope.empty());
    ASSERT_EQ(bin.selection.ranges.size(), 2u);
    EXPECT_TRUE(close(bin.selection.ranges[1].value, 2e-6));
}

TEST(ResolveModel, ItemsOfACard) {
    const Deck db = load_text(kCardDeck);

    const ModelParams all = model(db, "m5");
    EXPECT_EQ(names(all.params.items), "level lmin lmax wmin wmax vth0 vth0");
    EXPECT_TRUE(close(named(all.params.items, "lmin").value, 1e-6));
    ASSERT_EQ(all.params.items.size(), 7u);
    // a key that the card sets twice: the last one counts
    const Resolved& before = all.params.items[5];
    const Resolved& last = all.params.items[6];
    EXPECT_FALSE(before.has_value);
    EXPECT_TRUE(contains(before.unresolved, "the card sets `vth0` again, on line 5"));
    EXPECT_TRUE(last.has_value);
    EXPECT_EQ(last.value, 0.6);
    EXPECT_TRUE(has_caveat(last.caveats, "the card sets `vth0` 2 times (lines 5, 5)"));

    // the names asked for, in their order; one that the card does not set
    const ModelParams some = model(db, "m5", {"vth0", " TOX ", "Level", "LEVEL"});
    EXPECT_EQ(names(some.params.items), "vth0 vth0 TOX level");
    EXPECT_EQ(some.card.params_total, 7u);
    EXPECT_EQ(some.params.total, 4u);
    ASSERT_EQ(some.params.items.size(), 4u);
    const Resolved& missing = some.params.items[2];
    EXPECT_FALSE(missing.has_value);
    EXPECT_TRUE(missing.chain.empty());
    EXPECT_TRUE(contains(missing.unresolved, "the card does not set `TOX`"));

    // in pages
    ModelParams part;
    QueryError error;
    Page page;
    page.limit = 2;
    page.has_cursor = true;
    page.cursor = "2";
    EXPECT_TRUE(old::resolve_model(db.db(), "m5", {}, page, part, error));
    EXPECT_EQ(names(part.params.items), "lmax wmin");
    EXPECT_EQ(part.params.total, 7u);
    EXPECT_TRUE(part.params.has_next);
    EXPECT_EQ(part.params.next_cursor, "4");
    page.cursor = "x";
    EXPECT_FALSE(old::resolve_model(db.db(), "m5", {}, page, part, error));
    EXPECT_EQ(error.kind, QueryError::Kind::BadArgument);
}

TEST(ResolveModel, ElementWithAModel) {
    const Deck db = load_text(kCardDeck);

    const ModelParams r1 = model(db, "r1");
    EXPECT_EQ(r1.kind, "resistor");
    EXPECT_EQ(r1.model, "rmod");
    EXPECT_FALSE(r1.has_selection);
    EXPECT_EQ(r1.card.name, "rmod");
    EXPECT_EQ(r1.card.type, "r");
    EXPECT_EQ(named(r1.params.items, "rsh").value, 10);

    EXPECT_TRUE(contains(model_error(db, "r2"), "`r2` has no model: a word after the nodes"));
    EXPECT_EQ(model_error(db, "v1"), "`v1` is a vsource: it has no model card");
    EXPECT_TRUE(contains(model_error(db, "x1"), "`x1` is a subckt instance"));
    EXPECT_EQ(model_error(db, ""), "the path is empty: it names the root, not an element");
}
