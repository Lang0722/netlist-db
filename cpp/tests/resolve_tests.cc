// Tests of the queries `resolve_param`, `resolve_element` and
// `resolve_model`: the scope that a path names, the parameters that a line
// has, the values that HSPICE measured on golden decks, the caveats of a
// value, the card and the bin of an element, and the items of a card.
//
// The answers on every deck of the repository are compared with those of
// the Rust engine (see answers.py).
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include "check.h"
#include "query/load.h"
#include "query/params/resolve_element.h"
#include "query/params/resolve_model.h"
#include "query/params/resolve_param.h"

namespace {

namespace fs = std::filesystem;
using namespace spice::query;
using std::string;
using std::string_view;

// ------------------------------------------------------------------ decks

Database load_file(const string& path) {
    LoadOptions options;
    options.path = path;
    Database db;
    LoadError error;
    CHECK(load(options, db, error));
    return db;
}

// Loads `text` as the deck of the test `name` (in a temporary folder,
// which is removed after the load)
Database load_text(const string& name, const string& text) {
    const fs::path dir = fs::temp_directory_path() / ("spice_resolve_tests_" + name);
    fs::remove_all(dir);
    fs::create_directories(dir);
    const string path = (dir / "main.sp").string();
    std::ofstream(path, std::ios::binary) << text;
    Database db = load_file(path);
    fs::remove_all(dir);
    return db;
}

// The deck of the golden case `name`
Database load_golden(const string& name) {
    return load_file(string(SPICE_REPO_DIR) + "/golden/cases/" + name + "/deck.sp");
}

// ---------------------------------------------------------------- answers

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
Resolved param(const Database& db, string_view scope_path, string_view name) {
    Resolved answer;
    QueryError error;
    CHECK(resolve_param(db, scope_path, name, answer, error));
    return answer;
}

// The error of `resolve_param` (it must fail)
QueryError param_error(const Database& db, string_view scope_path, string_view name) {
    Resolved answer;
    QueryError error;
    CHECK(!resolve_param(db, scope_path, name, answer, error));
    return error;
}

// The answer of `resolve_element` (it must have one)
ElementParams element(const Database& db, string_view path) {
    ElementParams answer;
    QueryError error;
    CHECK(resolve_element(db, path, answer, error));
    return answer;
}

// The error of `resolve_element` (it must fail)
QueryError element_error(const Database& db, string_view path) {
    ElementParams answer;
    QueryError error;
    CHECK(!resolve_element(db, path, answer, error));
    return error;
}

// The parameter `name` among `params` (there must be one); an empty answer
// when there is none
Resolved named(const std::vector<Resolved>& params, string_view name) {
    for (const Resolved& param : params) {
        if (param.name == name) return param;
    }
    CHECK(false);
    return {};
}
Resolved named(const ElementParams& answer, string_view name) {
    return named(answer.params, name);
}

// The answer of `resolve_model` for the items `names` of the card, on one
// page (it must have one)
ModelParams model(const Database& db, string_view path, const std::vector<string>& names = {}) {
    ModelParams answer;
    QueryError error;
    Page page;
    page.limit = 1000;
    CHECK(resolve_model(db, path, names, page, answer, error));
    return answer;
}

// The message of the error of `resolve_model` (it must fail with a bad
// argument)
string model_error(const Database& db, string_view path) {
    ModelParams answer;
    QueryError error;
    CHECK(!resolve_model(db, path, {}, Page{}, answer, error));
    CHECK(error.kind == QueryError::Kind::BadArgument);
    return error.message;
}

// The value of the R line at `path` (it must have one)
double r_value(const Database& db, string_view path) {
    const Resolved r = named(element(db, path), "r");
    CHECK(r.has_value);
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

// ---------------------------------------------------------- resolve_param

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

void test_param_is_read_in_the_scope_of_the_instance() {
    const Database db = load_text("scope", kCellDeck);

    const Resolved top = param(db, "", "a");
    CHECK(top.has_value && top.value == 1);
    CHECK(top.chain.size() == 1 && top.chain[0].kind == StepKind::GlobalParam);

    const Resolved overridden = param(db, "x1", "A");
    CHECK(overridden.name == "a");
    CHECK(overridden.has_value && overridden.value == 3);
    CHECK(overridden.chain.size() == 1 && overridden.chain[0].kind == StepKind::InstanceOverride);
    CHECK(overridden.chain[0].scope == "x1");

    const Resolved defaulted = param(db, "x2", "a");
    CHECK(defaulted.has_value && defaulted.value == 2);
    CHECK(defaulted.chain.size() == 1 && defaulted.chain[0].kind == StepKind::SubcktDefault);

    // the chain: the body parameter, then the name that its text uses
    const Resolved ten = param(db, "x1", "ten");
    CHECK(ten.has_value && ten.value == 30);
    CHECK(ten.chain.size() == 2);
    CHECK(ten.chain[0].kind == StepKind::LocalParam && ten.chain[0].text == "a*10");
    CHECK(ten.chain[1].kind == StepKind::InstanceOverride && ten.chain[1].name == "a");
}

void test_param_that_no_scope_defines_is_not_found() {
    const Database db = load_text("not_found", kCellDeck);

    const QueryError close_name = param_error(db, "x1", "widt");
    CHECK(close_name.kind == QueryError::Kind::NotFound);
    CHECK(close_name.message == "no parameter named `widt`; did you mean width?");
    CHECK(close_name.suggestions == std::vector<string>{"width"});

    const QueryError far_name = param_error(db, "x1", "zzz");
    CHECK(far_name.message == "no parameter named `zzz`");
    CHECK(far_name.suggestions.empty());

    // a body parameter of the cell is not visible at the top level
    CHECK(param_error(db, "", "ten").kind == QueryError::Kind::NotFound);
}

void test_scope_of_a_param_is_an_instance_with_a_definition() {
    const Database db = load_text("not_a_scope", kCellDeck);

    const QueryError device = param_error(db, "r9", "a");
    CHECK(device.kind == QueryError::Kind::BadArgument);
    CHECK(contains(device.message, "`r9` is a resistor, not a subckt instance"));
    CHECK(contains(param_error(db, "x1.r1", "a").message, "`x1.r1` is a resistor"));

    const QueryError undefined = param_error(db, "x3", "a");
    CHECK(undefined.kind == QueryError::Kind::BadArgument);
    CHECK(contains(undefined.message, "calls subckt `nocell`, which has no visible definition"));
    CHECK(contains(undefined.message, "it has no scope"));

    CHECK(param_error(db, "x7", "a").kind == QueryError::Kind::NotFound);
}

// -------------------------------------------------------- resolve_element

void test_element_path_names_an_element() {
    const Database db = load_text("element_path", kCellDeck);

    const QueryError root = element_error(db, "");
    CHECK(root.kind == QueryError::Kind::BadArgument);
    CHECK(root.message == "the path is empty: it names the root, not an element");

    const QueryError missing = element_error(db, "x1.nope");
    CHECK(missing.kind == QueryError::Kind::NotFound);
    CHECK(missing.message == "no element named `x1.nope`");

    const ElementParams r1 = element(db, "X1.R1");
    CHECK(r1.path == "x1.r1" && r1.kind == "resistor" && r1.model.empty());
    CHECK(names(r1) == "r");
    const Resolved r = named(r1, "r");
    CHECK(r.has_value && r.value == 30);
    CHECK(r.chain.size() == 3 && r.chain[0].kind == StepKind::ElementParam);
    CHECK(r.chain[0].scope == "x1.r1" && r.chain[0].text == "ten");
}

// The overrides of an X line are its parameters; one with no visible
// definition keeps them and says so.
void test_parameters_of_an_x_line() {
    const Database db = load_text("x_line", kCellDeck);

    const ElementParams x1 = element(db, "x1");
    CHECK(x1.kind == "instance" && names(x1) == "a");
    CHECK(named(x1, "a").value == 3);
    CHECK(x1.caveats.empty());

    CHECK(element(db, "x2").params.empty());

    const ElementParams x3 = element(db, "x3");
    CHECK(names(x3) == "a");
    CHECK(has_caveat(x3.caveats, "no definition of subckt `nocell` is visible on this path"));
}

// Golden `ovr_scope_local`: the R values that HSPICE prints, among them
// an override whose text names a parameter that the new instance also
// defines (`x2 ... w=5 l='w*3'`: 15, not 12).
void test_overrides_are_read_in_the_scope_of_the_new_instance() {
    const Database db = load_golden("ovr_scope_local");
    CHECK(r_value(db, "r5") == 10);
    CHECK(r_value(db, "x1.r1") == 6);
    CHECK(r_value(db, "x2.r1") == 15);
    CHECK(r_value(db, "x3.r3") == 2);
    CHECK(r_value(db, "x4.r4") == 15);
    CHECK(r_value(db, "x6.r6") == 10);

    const Resolved l = named(element(db, "x2"), "l");
    CHECK(l.has_value && l.value == 15);
    CHECK(l.chain.size() == 2 && l.chain[1].kind == StepKind::InstanceOverride);
    CHECK(l.chain[1].name == "w" && l.chain[1].scope == "x2");
}

// Golden `nested_global`: under parhier=global the highest definition of
// a name wins. An override that it beats keeps its own value, and a
// caveat gives the value that the instance uses.
void test_override_that_a_higher_definition_beats() {
    const Database db = load_golden("nested_global");
    CHECK(r_value(db, "x6.xi.r6") == 3);
    CHECK(r_value(db, "x7.xi.r7") == 2);
    CHECK(r_value(db, "x8.xi.r8") == 6);
    CHECK(r_value(db, "x9.xm.xi.r9") == 4);
    CHECK(r_value(db, "x10.xi.r10") == 45);

    const Resolved beaten = named(element(db, "x6.xi"), "p");
    CHECK(beaten.has_value && beaten.value == 5);
    CHECK(has_caveat(beaten.caveats, "HSPICE does not use this override"));
    CHECK(has_caveat(beaten.caveats, "so the instance uses p = 3"));

    const Resolved used = named(element(db, "x6"), "p");
    CHECK(used.has_value && used.value == 3 && used.caveats.empty());
}

// Golden `src_delay_scale`, `elem_scale_cl`: the value of an R, C or L
// line is its own value times its `scale=`.
void test_scale_of_a_line_multiplies_its_value() {
    const Database sources = load_golden("src_delay_scale");
    const Resolved r = named(element(sources, "r6"), "r");
    CHECK(r.has_value && r.value == 2000);
    CHECK(r.chain.size() == 2 && r.chain[0].value == 1000 && r.chain[1].name == "scale");
    CHECK(has_caveat(r.caveats, "the line's `scale=2` multiplies the value as written (1000)"));
    CHECK(named(element(sources, "rl1"), "r").caveats.empty());

    const Database cl = load_golden("elem_scale_cl");
    CHECK(close(named(element(cl, "c1"), "c").value, 3e-12));
    CHECK(close(named(element(cl, "l1"), "l").value, 3e-9));
}

// Golden `src_delay_scale`, `src_sin_t0`: with no DC value on the line,
// `.op` uses the value of the function at t=0.
void test_source_with_no_dc_value_has_its_value_at_t0() {
    const Database db = load_golden("src_delay_scale");
    const double op_values[] = {1.2, 0.0, 0.5, 0.3, 0.7};
    for (int i = 0; i < 5; ++i) {
        const ElementParams source = element(db, "v" + std::to_string(i + 1));
        CHECK(source.kind == "vsource" && source.params.size() == 2);
        const Resolved dc = named(source, "dc");
        CHECK(dc.has_value && std::fabs(dc.value - op_values[i]) < 1e-12);
        CHECK(has_caveat(dc.caveats, "the line has no DC value"));
        // the function itself has no single value
        CHECK(!source.params[1].has_value && !source.params[1].unresolved.empty());
    }
    CHECK(names(element(db, "v1")) == "dc SIN"); // the function as the line writes it
    CHECK(names(element(db, "v6")) == "dc");
    CHECK(named(element(db, "v6"), "dc").caveats.empty());

    const Database phase = load_golden("src_sin_t0");
    CHECK(close(named(element(phase, "v1"), "dc").value, 1.2));
    CHECK(close(named(element(phase, "v2"), "dc").value, 0.2));
}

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

void test_parameters_of_a_source_with_a_dc_value() {
    const Database db = load_text("source", kCaveatDeck);
    const ElementParams v1 = element(db, "v1");
    CHECK(names(v1) == "dc pulse ac acphase");
    CHECK(named(v1, "dc").value == 1);
    CHECK(named(v1, "ac").value == 2 && named(v1, "acphase").value == 90);
    const Resolved pulse = named(v1, "pulse");
    CHECK(!pulse.has_value);
    CHECK(contains(pulse.unresolved, "a pulse waveform has no single value"));
}

void test_caveats_of_a_value() {
    const Database db = load_text("caveats", kCaveatDeck);

    // TC1 at a temperature other than TNOM: 10 * (1 + 0.01 * 25)
    const Resolved r = named(element(db, "x1.r1"), "r");
    CHECK(r.has_value && r.value == 10);
    CHECK(has_caveat(r.caveats, "TC1/TC2 are set and the temperature is 50 (TNOM 25)"));
    CHECK(has_caveat(r.caveats, "= 12.5 at that temperature"));

    // a multiplier of zero: on the parameter and on the element
    const ElementParams r2 = element(db, "x1.r2");
    CHECK(has_caveat(named(r2, "m").caveats, "HSPICE rejects a multiplier of zero or less"));
    CHECK(has_caveat(r2.caveats, "`r2` has `m=0`"));

    // `.option scale` on the geometry of a device
    const ElementParams m1 = element(db, "x1.m1");
    CHECK(m1.kind == "mosfet" && m1.model == "nch" && names(m1) == "w l");
    CHECK(has_caveat(named(m1, "w").caveats, "`.option scale` is set"));
    CHECK(has_caveat(named(m1, "l").caveats, "`.option scale` is set"));

    // a sweep of a source of the top level, and a name that an `.alter`
    // block changes
    const Resolved dc = named(element(db, "v1"), "dc");
    CHECK(has_caveat(dc.caveats, "`v1` is swept by .dc"));
    CHECK(has_caveat(dc.caveats, "`a` is changed by .alter #1"));
    CHECK(named(element(db, "v2"), "dc").caveats.empty());
    CHECK(has_caveat(param(db, "x1", "a").caveats, "`a` is changed by .alter #1"));
}

// ---------------------------------------------------------- resolve_model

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

void test_bin_of_a_mosfet() {
    const Database db = load_text("bins", kCardDeck);

    // the first bin holds L=0.5u
    const ModelParams first = model(db, "m1");
    CHECK(first.kind == "mosfet" && first.model == "nch");
    CHECK(first.has_card && first.unresolved.empty());
    CHECK(first.card.name == "nch.1" && first.card.type == "nmos");
    CHECK(first.card.def == "(top level)" && first.card.scope.empty());
    CHECK(first.card.loc.line == 4 && first.card.params_total == 6);
    CHECK(first.has_selection && first.selection.by == "bin");
    CHECK(first.selection.bins_passed == 0 && first.selection.ranges.size() == 2);
    const BinRange& length = first.selection.ranges[0];
    CHECK(length.name == "l" && close(length.value, 0.5e-6));
    CHECK(length.min == 0 && close(length.max, 1e-6));
    CHECK(has_caveat(first.caveats, "evaluated where the card is defined"));
    CHECK(has_caveat(first.caveats, "these are the values written on the card"));

    // the second one holds L=2u; its width is the width of one finger
    const ModelParams second = model(db, "m5");
    CHECK(second.card.name == "nch.2" && second.selection.bins_passed == 1);
    CHECK(second.selection.has_l && close(second.selection.l, 2e-6));
    CHECK(second.selection.has_w && close(second.selection.w, 40e-6));
    CHECK(second.selection.has_nf && second.selection.nf == 8);
    const BinRange& width = second.selection.ranges[1];
    CHECK(width.name == "w" && close(width.value, 5e-6) && close(width.max, 10e-6));
}

void test_mosfet_with_no_card() {
    const Database db = load_text("no_card", kCardDeck);

    const ModelParams outside = model(db, "m2");
    CHECK(!outside.has_card && outside.params.items.empty() && outside.params.total == 0);
    CHECK(outside.unresolved == "none of the 2 bins `nch.N` holds L=2e-5, W=1e-6");
    CHECK(outside.selection.by.empty() && outside.selection.bins_passed == 2);

    const ModelParams no_limits = model(db, "m3");
    CHECK(contains(no_limits.unresolved, "model `nolim.1` has a `.` in its name"));
    CHECK(contains(no_limits.unresolved, "HSPICE stops at a bin without them"));

    const ModelParams no_length = model(db, "m6");
    CHECK(no_length.unresolved == "L=0: HSPICE stops at this size");
    CHECK(no_length.selection.has_l && no_length.selection.l == 0);
}

// The nearest card on the instance path is the card, and its items are
// evaluated in the instance that holds it.
void test_card_is_looked_up_along_the_path() {
    const Database db = load_text("card_path", kCardDeck);

    const ModelParams top = model(db, "m4");
    CHECK(top.selection.by == "exact" && top.card.def == "(top level)");
    CHECK(named(top.params.items, "vth0").value == -0.4);

    const ModelParams inside = model(db, "x1.m1");
    CHECK(inside.card.name == "pch" && inside.card.def == "cell" && inside.card.scope == "x1");
    const Resolved vth0 = named(inside.params.items, "vth0");
    CHECK(vth0.has_value && vth0.value == -0.7);
    CHECK(vth0.chain.size() == 2 && vth0.chain[0].kind == StepKind::ModelParam);
    CHECK(vth0.chain[0].scope == "x1" && vth0.chain[0].text == "-vt");
    CHECK(vth0.chain[1].kind == StepKind::SubcktDefault);
    CHECK(named(model(db, "x2.m1").params.items, "vth0").value == -0.9);

    // the cell has no bin of `nch`: the bins of the top level serve it
    const ModelParams bin = model(db, "x1.m2");
    CHECK(bin.card.name == "nch.2" && bin.card.scope.empty());
    CHECK(close(bin.selection.ranges[1].value, 2e-6));
}

void test_items_of_a_card() {
    const Database db = load_text("card_items", kCardDeck);

    const ModelParams all = model(db, "m5");
    CHECK(names(all.params.items) == "level lmin lmax wmin wmax vth0 vth0");
    CHECK(close(named(all.params.items, "lmin").value, 1e-6));
    // a key that the card sets twice: the last one counts
    const Resolved& before = all.params.items[5];
    const Resolved& last = all.params.items[6];
    CHECK(!before.has_value);
    CHECK(contains(before.unresolved, "the card sets `vth0` again, on line 5"));
    CHECK(last.has_value && last.value == 0.6);
    CHECK(has_caveat(last.caveats, "the card sets `vth0` 2 times (lines 5, 5)"));

    // the names asked for, in their order; one that the card does not set
    const ModelParams some = model(db, "m5", {"vth0", " TOX ", "Level", "LEVEL"});
    CHECK(names(some.params.items) == "vth0 vth0 TOX level");
    CHECK(some.card.params_total == 7 && some.params.total == 4);
    const Resolved& missing = some.params.items[2];
    CHECK(!missing.has_value && missing.chain.empty());
    CHECK(contains(missing.unresolved, "the card does not set `TOX`"));

    // in pages
    ModelParams part;
    QueryError error;
    Page page;
    page.limit = 2;
    page.has_cursor = true;
    page.cursor = "2";
    CHECK(resolve_model(db, "m5", {}, page, part, error));
    CHECK(names(part.params.items) == "lmax wmin");
    CHECK(part.params.total == 7 && part.params.has_next && part.params.next_cursor == "4");
    page.cursor = "x";
    CHECK(!resolve_model(db, "m5", {}, page, part, error));
    CHECK(error.kind == QueryError::Kind::BadArgument);
}

void test_element_with_a_model() {
    const Database db = load_text("with_model", kCardDeck);

    const ModelParams r1 = model(db, "r1");
    CHECK(r1.kind == "resistor" && r1.model == "rmod" && !r1.has_selection);
    CHECK(r1.card.name == "rmod" && r1.card.type == "r");
    CHECK(named(r1.params.items, "rsh").value == 10);

    CHECK(contains(model_error(db, "r2"), "`r2` has no model: a word after the nodes"));
    CHECK(model_error(db, "v1") == "`v1` is a vsource: it has no model card");
    CHECK(contains(model_error(db, "x1"), "`x1` is a subckt instance"));
    CHECK(model_error(db, "") == "the path is empty: it names the root, not an element");
}

} // namespace

int main() {
    test_param_is_read_in_the_scope_of_the_instance();
    test_param_that_no_scope_defines_is_not_found();
    test_scope_of_a_param_is_an_instance_with_a_definition();
    test_element_path_names_an_element();
    test_parameters_of_an_x_line();
    test_overrides_are_read_in_the_scope_of_the_new_instance();
    test_override_that_a_higher_definition_beats();
    test_scale_of_a_line_multiplies_its_value();
    test_source_with_no_dc_value_has_its_value_at_t0();
    test_parameters_of_a_source_with_a_dc_value();
    test_caveats_of_a_value();
    test_bin_of_a_mosfet();
    test_mosfet_with_no_card();
    test_card_is_looked_up_along_the_path();
    test_items_of_a_card();
    test_element_with_a_model();
    return test_result("resolve tests");
}
