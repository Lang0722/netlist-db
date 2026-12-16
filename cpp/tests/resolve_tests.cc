// Tests of the queries `resolve_param` and `resolve_element`: the scope
// that a path names, the parameters that a line has, the values that
// HSPICE measured on golden decks, and the caveats of a value.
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

// The parameter `name` of `answer` (it must have one); an empty answer
// when it has none
Resolved named(const ElementParams& answer, string_view name) {
    for (const Resolved& param : answer.params) {
        if (param.name == name) return param;
    }
    CHECK(false);
    return {};
}

// The value of the R line at `path` (it must have one)
double r_value(const Database& db, string_view path) {
    const Resolved r = named(element(db, path), "r");
    CHECK(r.has_value);
    return r.value;
}

// The names of the parameters of `answer`, in order, with a blank between
string names(const ElementParams& answer) {
    string out;
    for (const Resolved& param : answer.params) {
        if (!out.empty()) out += ' ';
        out += param.name;
    }
    return out;
}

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
    return test_result("resolve tests");
}
