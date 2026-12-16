// Tests of the lowering: what each kind of statement and element line
// gives in the model, the include walk and its diagnostics, and the
// golden decks whose answers depend on the lowering.
//
// These are the tests of the Rust lowering (query/src/lower/tests.rs),
// one for one.
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "check.h"
#include "query/load.h"
#include "query/lower/lowering.h"
#include "query/model.h"
#include "query/show.h"
#include "query/text.h"
#include "spice/tree.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace {

namespace fs = std::filesystem;
using namespace spice::query;
using spice::starts_with;
using std::string;

using Strings = std::vector<string>;
// (name, text): the files of a deck, the parameters of an element
using Pairs = std::vector<std::pair<string, string>>;

// ------------------------------------------------------------------ decks

// The path of a file of the repository
string repo(const string& file) { return string(SPICE_REPO_DIR) + "/" + file; }

// A deck in a new temporary folder, which is removed at the end.
struct TempDeck {
    fs::path dir;
    string main; // the first file

    // Writes `files` into a new folder for the test `name`.
    TempDeck(const string& name, const Pairs& files)
        : dir(fs::temp_directory_path() / ("spice_lower_tests_" + name)) {
        fs::remove_all(dir);
        for (const auto& [file, text] : files) write(file, text);
        main = (dir / files[0].first).string();
    }
    ~TempDeck() { fs::remove_all(dir); }

    // Writes the file `file` of the deck (its folders are made).
    void write(const string& file, const string& text) const {
        fs::path path = dir / file;
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << text;
    }
};

Database load(const string& path) {
    LoadOptions options;
    options.path = path;
    Database db;
    LoadError error;
    CHECK(spice::query::load(options, db, error));
    return db;
}

// The database of the deck `files`, written for the test `name`
Database load_deck(const string& name, const Pairs& files) {
    TempDeck deck(name, files);
    return load(deck.main);
}

// ------------------------------------------------------------------ texts

bool contains(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

// `text` with `to` in the place of each `from`
string replace_all(string text, std::string_view from, std::string_view to) {
    std::size_t at = text.find(from);
    while (at != string::npos) {
        text.replace(at, from.size(), to);
        at = text.find(from, at + to.size());
    }
    return text;
}

// -------------------------------------------------------------- the model

// The Sym of `name`, or kNoSym for a name that the deck does not have
Sym sym(const Database& db, std::string_view name) {
    Sym found;
    return db.names.find(name, found) ? found : kNoSym;
}

// The definition that `name` stands for in the scope `scope`, or kNoDef
DefId def_in(const Database& db, DefId scope, std::string_view name) {
    return db.def_named(scope, sym(db, name));
}

// The active top-level definition `name`
const Def& top_def(const Database& db, std::string_view name) {
    DefId id = def_in(db, kRoot, name);
    CHECK(id != kNoDef);
    return db.def(id == kNoDef ? kRoot : id);
}

Strings elem_names(const Database& db, const Def& def) {
    Strings names;
    for (const Element& e : def.elements) names.emplace_back(db.name(e.name));
    return names;
}

const Element& element(const Database& db, const Def& def, std::string_view name) {
    static const Element none;
    Sym wanted = sym(db, name);
    auto found = std::find_if(def.elements.begin(), def.elements.end(),
                              [&](const Element& e) { return e.name == wanted; });
    CHECK(found != def.elements.end());
    return found != def.elements.end() ? *found : none;
}

// The parameter `index` of `e`
const ParamDef& param(const Def& def, const Element& e, std::size_t index) {
    static const ParamDef none;
    CHECK(index < e.params.size());
    return index < e.params.size() ? def.element_params[e.params.start + index] : none;
}

// The value of `p` as written. A number with no text is `number 0`.
string text(const Database& db, const ParamDef& p) {
    if (p.has_text) return string(db.text(p.text));
    return p.has_num ? "number " + spice::plain_text(p.num) : "no value";
}

// The text of `p` on one line, as answers show it
string param_text(const Database& db, const ParamDef& p) { return span_text(db, p.text); }

Strings param_names(const Database& db, const std::vector<ParamDef>& params) {
    Strings names;
    for (const ParamDef& p : params) names.emplace_back(db.name(p.name));
    return names;
}

// (name, text) of the parameters of `e`
Pairs params(const Database& db, const Def& def, const Element& e) {
    Pairs found;
    for (std::size_t k = 0; k < e.params.size(); ++k) {
        const ParamDef& p = param(def, e, k);
        found.push_back({string(db.name(p.name)), text(db, p)});
    }
    return found;
}

// The top-level element `name`
const Element& top_element(const Database& db, std::string_view name) {
    return element(db, db.def(kRoot), name);
}
// (name, text) of its parameters
Pairs top_params(const Database& db, std::string_view name) {
    return params(db, db.def(kRoot), top_element(db, name));
}
// Its parameter `index`
const ParamDef& top_param(const Database& db, std::string_view name, std::size_t index) {
    return param(db.def(kRoot), top_element(db, name), index);
}

Strings pins(const Database& db, const Def& def, const Element& e) {
    Strings names;
    for (std::uint32_t k = e.pins.start; k < e.pins.end; ++k) {
        names.emplace_back(db.name(def.pins[k]));
    }
    return names;
}

// (node1, node2, line, alter, in an `.if` branch) of a `.connect` statement
using ConnectLine = std::tuple<string, string, std::uint32_t, std::uint32_t, bool>;

std::vector<ConnectLine> connects(const Database& db, const Def& def) {
    std::vector<ConnectLine> found;
    for (const ConnectDef& c : def.connects) {
        found.emplace_back(db.name(c.node1), db.name(c.node2), c.loc.line, c.alter, c.in_if());
    }
    return found;
}

// -------------------------------------------------------- the diagnostics

// The line `loc` as the name of its file and its line: `main.sp:4`
string at(const Database& db, LocIdx loc) {
    return file_line(fs::path(db.files[loc.file].path).filename().string(), loc.line);
}

// A diagnostic, as the tests compare it
struct Reported {
    Level level = Level::Error;
    string at; // see `at`; empty for a diagnostic with no line
    string message;

    bool operator==(const Reported& other) const {
        return level == other.level && at == other.at && message == other.message;
    }
};

// The diagnostics with `code`
std::vector<Reported> diags_of(const Database& db, std::string_view code) {
    std::vector<Reported> found;
    for (const Diag& d : db.diags) {
        if (d.code == code) found.push_back({d.level, d.has_loc ? at(db, d.loc) : "", d.message});
    }
    return found;
}

// The diagnostic with `code`, when there is one and no more (else a check
// fails)
Reported one_diag(const Database& db, std::string_view code) {
    std::vector<Reported> found = diags_of(db, code);
    CHECK(found.size() == 1);
    return found.size() == 1 ? found[0] : Reported();
}

// Where the diagnostics with `code` are
Strings lines_of(const Database& db, std::string_view code) {
    Strings lines;
    for (const Reported& d : diags_of(db, code)) lines.push_back(d.at);
    return lines;
}

// The codes of all the diagnostics, in their order
Strings codes(const Database& db) {
    Strings found;
    for (const Diag& d : db.diags) found.emplace_back(d.code);
    return found;
}

// The number of diagnostics of the level Error
std::size_t errors(const Database& db) {
    std::size_t count = 0;
    for (const Diag& d : db.diags) count += d.level == Level::Error;
    return count;
}

// ------------------------------------------------------------- the tests

void test_include_inside_subckt_belongs_to_def() {
    Database db = load(repo("tests/top.sp"));
    Strings names;
    for (std::uint32_t id = 1; id < db.defs.size(); ++id) names.push_back(def_name(db, DefId{id}));
    CHECK(names == (Strings{"DEMO", "UNITS"}));
    const Def& demo = top_def(db, "demo");
    CHECK(elem_names(db, demo) == (Strings{"X0.CCC"}));
    CHECK(demo.defaults.size() == 2);
    // top level: X0.BBB from inc1.sp (line 2), then X0.AAA
    CHECK(elem_names(db, db.def(kRoot)) == (Strings{"X0.BBB", "X0.AAA"}));
    // `.lib '../lib.sp' pre_layout` in inc2.sp, inside DEMO (the
    // parser does not read `.params flag=1`: an unknown command)
    CHECK(param_names(db, demo.params) == (Strings{"prelayout", "flag_cc"}));
    // units.sp: `.param` lines inside UNITS
    CHECK(top_def(db, "units").params.size() >= 10);

    Database golden = load(repo("golden/cases/include_in_subckt/deck.sp"));
    const Def& holder = top_def(golden, "holder");
    CHECK(elem_names(golden, holder) == (Strings{"ri", "rj", "r0"}));
    const Element& rj = element(golden, holder, "rj");
    CHECK(params(golden, holder, rj) == (Pairs{{"r", "pv*2"}}));
    CHECK(at(golden, rj.loc) == "inc.sp:3");
}

void test_duplicate_first_is_active() {
    Database db = load(repo("golden/cases/dup_subckt/deck.sp"));
    CHECK(db.defs.size() == 3);
    const Def& first = top_def(db, "inv");
    CHECK(first.loc.line == 2);
    CHECK(first.has_dup && first.dup_of == kNoDef);
    CHECK(db.defs[2].dup_of == DefId{1});
    CHECK(params(db, first, element(db, first, "r1")) == (Pairs{{"r", "1"}}));
}

void test_nested_definitions() {
    Database db = load(repo("golden/cases/nested_def/deck.sp"));
    Strings names;
    for (std::uint32_t id = 0; id < db.defs.size(); ++id) names.push_back(def_name(db, DefId{id}));
    CHECK(names == (Strings{"(top level)", "cell", "outer", "outer>cell", "outer>deep"}));
    const Def& outer = top_def(db, "outer");
    CHECK(outer.nested == (std::vector<DefId>{DefId{3}, DefId{4}}));
    CHECK(db.defs[3].parent == DefId{2});
    CHECK(db.defs[1].parent == kNoDef);
    CHECK(db.def(kRoot).nested == (std::vector<DefId>{DefId{1}, DefId{2}}));
    // nested `cell` has its own index entry; not a duplicate
    CHECK(def_in(db, DefId{2}, "cell") == DefId{3});
    CHECK(def_in(db, kRoot, "cell") == DefId{1});
    for (const Def& def : db.defs) CHECK(def.dup_of == kNoDef);
    // `X` lines keep the callee name only
    Sym cell = sym(db, "cell");
    const Element& xc = element(db, outer, "xc");
    CHECK(xc.kind == ElemKind::Instance);
    CHECK(xc.callee == cell);
    CHECK(pins(db, outer, xc) == (Strings{"a", "b"}));
    CHECK(element(db, db.defs[4], "xc").callee == cell);
    CHECK(db.root.kind == Root::Kind::TopLevel);
}

void test_element_lowering() {
    Database db = load_deck("elements", {{"main.sp", "* t\n"
                                                     ".model nch nmos level=1\n"
                                                     "R1 a b 1k tc1=1e-3\n"
                                                     "R2 a b rmod 2k\n"
                                                     "R3 a b r='2*x' m=2\n"
                                                     "C1 a 0 c=10pF\n"
                                                     "M1 d g s b nch 2u 1u\n"
                                                     "M2 d g s nch W=0.135u L=40.00n\n"
                                                     "M3 d g s b e1 nch w=1u\n"
                                                     "V1 a 0 1.2\n"
                                                     "V2 a 0 PULSE(0,1,0,1n,1n,5n,10n)\n"
                                                     "I1 a 0 PWL(0 0 1n 1m\n"
                                                     "+ 2n 0)\n"
                                                     "Q1 c b e qmod 2\n"
                                                     "D1 a k dmod\n"
                                                     "X1 a b inv WN=2u m=2\n"
                                                     "E1 out 0 in 0 2\n"}});
    const Def& top = db.def(kRoot);
    auto p = [&](const char* name) { return top_params(db, name); };
    CHECK(p("r1") == (Pairs{{"r", "1k"}, {"tc1", "1e-3"}}));
    CHECK(p("r2") == (Pairs{{"r", "2k"}}));
    CHECK(top_element(db, "r2").model == sym(db, "rmod"));
    CHECK(p("r3") == (Pairs{{"r", "2*x"}, {"m", "2"}}));
    // the keyword value as written
    CHECK(p("c1") == (Pairs{{"c", "10pF"}}));
    // the positional names take the deck's first spelling, from M2's
    // `W=` and `L=` (a later line)
    CHECK(p("m1") == (Pairs{{"L", "2u"}, {"W", "1u"}}));
    CHECK(p("m2") == (Pairs{{"W", "0.135u"}, {"L", "40.00n"}}));
    CHECK(pins(db, top, top_element(db, "m2")) == (Strings{"d", "g", "s"}));
    CHECK(pins(db, top, top_element(db, "m3")) == (Strings{"d", "g", "s", "b", "e1"}));
    CHECK(p("v1") == (Pairs{{"dc", "1.2"}}));
    // names as written
    CHECK(p("v2") == (Pairs{{"PULSE", "0,1,0,1n,1n,5n,10n"}}));
    // a source function: its arguments only, as written
    CHECK(p("i1") == (Pairs{{"PWL", "0 0 1n 1m\n+ 2n 0"}}));
    CHECK(p("q1") == (Pairs{{"area", "2"}}));
    CHECK(top_element(db, "d1").model == sym(db, "dmod"));
    CHECK(p("x1") == (Pairs{{"WN", "2u"}, {"m", "2"}}));
    CHECK(top_element(db, "x1").callee == sym(db, "inv"));
    const Element& e1 = top_element(db, "e1");
    CHECK(e1.kind == ElemKind::Other && e1.letter == 'e');
    CHECK(kind_name(e1.kind, e1.letter) == "e");
    CHECK(pins(db, top, e1) == (Strings{"out", "0", "in", "0"}));
    CHECK(top.models.size() == 1);
    // numbers: text as written, value as read
    ParamDef w = top_param(db, "m2", 0);
    CHECK(w.has_num && w.num == 0.135e-6);
}

void test_alter_flags() {
    Database db = load(repo("golden/cases/alter/deck.sp"));
    const Def& top = db.def(kRoot);
    std::vector<std::pair<string, std::uint32_t>> alters;
    for (const ParamDef& p : top.params) alters.push_back({text(db, p), p.alter});
    CHECK(alters == (std::vector<std::pair<string, std::uint32_t>>{{"1k", 0}, {"3k", 1}}));
    std::vector<std::uint32_t> r2;
    for (const Element& e : top.elements) {
        if (e.name == sym(db, "r2")) r2.push_back(e.alter);
    }
    CHECK(r2 == (std::vector<std::uint32_t>{0, 2}));
    CHECK(db.alters.size() == 2);
}

void test_options_globals_temps() {
    Database db = load(repo("golden/cases/global_net/deck.sp"));
    CHECK(db.globals == (std::vector<Sym>{sym(db, "vdd")}));
    db = load(repo("golden/cases/temper/deck.sp"));
    CHECK(db.temps.size() == 1 && db.temps[0].has_num && db.temps[0].num == 50.0);
    db = load(repo("tests/top.sp"));
    // `.option gmindc=1e-14 scale=0.9` in the `pre_layout` section
    Pairs options;
    for (const ParamDef& p : db.options) options.push_back({string(db.name(p.name)), text(db, p)});
    CHECK(options == (Pairs{{"gmindc", "1e-14"}, {"scale", "0.9"}}));
    // A `.temp` line with no value gives no temperature, with a Warning
    // (only the Info `analysis_commands` before). Not probed. HSPICE splits
    // the values of `.temp 25,50` at the comma (decks `t_comma*`), so that
    // line gives 25. The `=` of `.temp=25` is skipped, as the model
    // selector does (not probed).
    db = load_deck("temp_not_read",
                   {{"main.sp", "* t\n.temp=25\n.temp 25,50\n.temp\n.TEMP 30\n"}});
    CHECK(lines_of(db, "temp_not_read") == (Strings{"main.sp:4"}));
    std::vector<double> temps;
    for (const ParamDef& p : db.temps) {
        CHECK(p.has_num);
        temps.push_back(p.num);
    }
    CHECK(temps == (std::vector<double>{25.0, 25.0, 30.0}));
    // HSPICE reads a value in quotes (probes `.temp "50"` and `.temp '50'`:
    // `temp= 50.000`), and it rejects a group (`.temp (50)`)
    for (string line : {".temp \"50\"", ".temp '50'"}) {
        db = load_deck("temp_quoted", {{"main.sp", "* t\n" + line + "\n"}});
        CHECK(db.temps.size() == 1);
    }
    db = load_deck("temp_group", {{"main.sp", "* t\n.temp (50)\n"}});
    CHECK(db.temps.empty());
    CHECK(diags_of(db, "syntax_error").size() == 1);
}

// The parser leaves the upper limit of the nodes of a MOSFET to the
// readers of the line.
void test_mosfet_node_count() {
    Database db = load_deck("mos_nodes", {{"main.sp", "* t\n"
                                                      "M1 d g s b x y z w nch W=1u\n"
                                                      "M2 d g s b x y z nch W=1u\n"
                                                      "M3 d g nch\n"}});
    CHECK(lines_of(db, "node_count") == (Strings{"main.sp:2", "main.sp:4"}));
    CHECK(elem_names(db, db.def(kRoot)) == (Strings{"M2"}));
}

void test_funcs_and_macro() {
    Database db = load(repo("golden/cases/funcs/deck.sp"));
    std::vector<FuncDef> funcs = db.def(kRoot).funcs;
    CHECK(funcs.size() == 1 && funcs[0].args.size() == 2 && !db.text(funcs[0].body).empty());
    db = load(repo("golden/cases/macro_eom/deck.sp"));
    const Def& inv = top_def(db, "inv");
    CHECK(inv.defaults.size() == 1);
    CHECK(elem_names(db, inv) == (Strings{"r1"}));
}

void test_twice_included_file_reports_once() {
    Database db = load_deck("twice", {{"main.sp", "* t\n.inc 'a.sp'\n.inc 'a.sp'\n"},
                                      {"a.sp", "R1 a b 1\nR2 a b\n"}});
    // both copies are in the model
    CHECK(db.def(kRoot).elements.size() == 2);
    // the error of `R2 a b` is reported once
    CHECK(diags_of(db, "no_value").size() == 1);
}

void test_diagnostics_in_document_order() {
    Database db = load_deck(
        "order", {{"main.sp", "* t\nR1 a b\n.subckt s a\nR2 a b\n.ends\nR3 a b\n"}});
    CHECK(lines_of(db, "no_value") == (Strings{"main.sp:2", "main.sp:4", "main.sp:6"}));
}

void test_temp_decks_are_removed() {
    fs::path dir;
    {
        TempDeck deck("removed", {{"main.sp", "* t\nR1 a b 1\n"}});
        dir = deck.dir;
        CHECK(fs::is_directory(dir));
    }
    CHECK(!fs::exists(dir));
}

void test_interner_single_copy() {
    // the X line comes first: its spellings are the first ones
    Database db = load_deck("spelling", {{"main.sp", "* t\n"
                                                     "X1 VDD 0 INV WN=2u\n"
                                                     ".subckt Inv A b wn=1u\n"
                                                     "R1 A b 1k\n"
                                                     ".param Pv=1\n"
                                                     ".ends\n"
                                                     "r2 vdd Gnd 1\n"}});
    const Def& inv = top_def(db, "inv");
    CHECK(db.name(inv.name) == "INV");
    Strings ports;
    for (Sym port : inv.ports) ports.emplace_back(db.name(port));
    CHECK(ports == (Strings{"A", "b"}));
    CHECK(param_names(db, inv.defaults) == (Strings{"WN"}));
    CHECK(param_names(db, inv.params) == (Strings{"Pv"}));
    CHECK(elem_names(db, inv) == (Strings{"R1"}));
    const Def& top = db.def(kRoot);
    CHECK(elem_names(db, top) == (Strings{"X1", "r2"}));
    CHECK(pins(db, top, top_element(db, "x1")) == (Strings{"VDD", "0"}));
    CHECK(pins(db, top, top_element(db, "R2")) == (Strings{"VDD", "Gnd"}));
    const Element& x1 = top_element(db, "x1");
    CHECK(x1.callee == inv.name);
    CHECK(params(db, top, x1) == (Pairs{{"WN", "2u"}}));
}

void test_builtin_names_take_deck_spelling() {
    // `r`, `l`, `w`, `dc`, model types, ... are names that lowering adds
    // itself. Their first spelling in the deck is the one answers show,
    // also when the deck spells them after lowering added them. The
    // deck spells them as a keyword (`DC 1`, `AC=2`, `C=1p`, `L=1n`),
    // as a model type (`.model nch NMOS`), as `.TEMP`, or as any other
    // name (`.param R=2`, a net `Nmos`).
    Database db = load_deck("builtins", {{"main.sp", "* t\n"
                                                     ".model nch NMOS level=1\n"
                                                     "R1 a b 1k\n"
                                                     "M1 d g s b nch 2u 1u\n"
                                                     "V1 a 0 DC 1 AC=2\n"
                                                     ".param R=2 Dc=3\n"
                                                     "X1 Nmos b inv W=2\n"
                                                     "C1 a b C=1p\n"
                                                     "L1 a b lmod L='2*x'\n"
                                                     "V2 b 0 dc=2 ac 1\n"
                                                     ".model rm R\n"
                                                     "R2 a b rm 1k\n"
                                                     ".TEMP 50\n"}});
    auto p = [&](const char* name) { return top_params(db, name); };
    CHECK(p("r1") == (Pairs{{"R", "1k"}}));
    CHECK(p("m1") == (Pairs{{"L", "2u"}, {"W", "1u"}}));
    CHECK(p("v1") == (Pairs{{"DC", "1"}, {"AC", "2"}}));
    CHECK(p("v2") == (Pairs{{"DC", "2"}, {"AC", "1"}}));
    CHECK(p("x1") == (Pairs{{"W", "2"}}));
    CHECK(p("c1") == (Pairs{{"C", "1p"}}));
    CHECK(p("l1") == (Pairs{{"L", "2*x"}}));
    CHECK(pins(db, db.def(kRoot), top_element(db, "x1")) == (Strings{"NMOS", "b"}));
    Strings kinds;
    for (const ModelDef& model : db.def(kRoot).models) kinds.emplace_back(db.name(model.kind));
    CHECK(kinds == (Strings{"NMOS", "R"}));
    CHECK(param_names(db, db.def(kRoot).params) == (Strings{"R", "DC"}));
    CHECK(param_names(db, db.temps) == (Strings{"TEMP"}));
    // No deck spelling: the built-in spelling.
    db = load_deck("builtins_plain", {{"main.sp", "* t\n"
                                                  ".model nch nmos\n"
                                                  "R1 a b 1k\n"
                                                  "V1 a 0 1 AC 1 0\n"
                                                  "M1 d g s b nch 2u\n"}});
    CHECK(p("r1") == (Pairs{{"r", "1k"}}));
    CHECK(p("v1") == (Pairs{{"dc", "1"}, {"AC", "1"}, {"acphase", "0"}}));
    CHECK(p("m1") == (Pairs{{"l", "2u"}}));
    CHECK(db.name(db.def(kRoot).models[0].kind) == "nmos");
    // `R=` is the first spelling, also with spaces and an expression.
    for (string line : {"R1 a b R=1k", "R1 a b rmod R = 1k", "R1 a b R='1k'"}) {
        db = load_deck("builtins_r", {{"main.sp", "* t\n" + line + "\n"}});
        CHECK(db.name(top_param(db, "r1", 0).name) == "R");
    }
}

void test_keyword_value_text() {
    Database db = load_deck("kw_text", {{"main.sp", "* t\n"
                                                    "R1 a b r=1k\n"
                                                    "C1 a 0 c=10pF\n"
                                                    "R2 2 0 1k r=3k\n"
                                                    "R3 a b 2k\n"
                                                    "+ r = 4k $X=9k\n"
                                                    "R4 a b rmod R=5K\n"
                                                    "L1 a b l='2*x'\n"
                                                    "R5 a b 3000 r=3k\n"}});
    auto p = [&](const char* name) { return top_params(db, name); };
    CHECK(p("r1") == (Pairs{{"r", "1k"}}));
    CHECK(p("c1") == (Pairs{{"c", "10pF"}}));
    CHECK(p("r2") == (Pairs{{"r", "3k"}}));
    CHECK(p("r3") == (Pairs{{"r", "4k"}}));
    CHECK(p("r4") == (Pairs{{"r", "5K"}}));
    CHECK(p("l1") == (Pairs{{"l", "2*x"}}));
    // the text of the winning `r=`, not the positional number
    CHECK(p("r5") == (Pairs{{"r", "3k"}}));
    ParamDef r3 = top_param(db, "r3", 0);
    CHECK(r3.has_num && r3.num == 4e3 && r3.loc.line == 6);
}

void test_key_value_next_line() {
    // `after_eq`: the `=` can end the line before the `+` line of the
    // value (golden `kw_value_next_line`)
    auto eq_before = [](const string& text, const char* value) {
        return after_eq(text, text.rfind(value));
    };
    CHECK(eq_before("r1 a b r=\n+ 5k", "5k"));
    CHECK(eq_before("r1 a b r= $ c\n* c\n\n   \n+ 5k", "5k"));
    CHECK(eq_before("r1 a b r=\n+ $ c\n+ 5k", "5k"));
    CHECK(eq_before("r1 a b r=\n+ '5k'", "5k'"));
    CHECK(eq_before("r1 a b\n+ r=\n+ 5k", "5k"));
    CHECK(!eq_before("r1 a b\n+ 5k", "5k"));
    CHECK(!eq_before("r1 a b r='a'\n+ 5k", "5k"));
    CHECK(!eq_before("r1 a b 'x=$'\n+ 5k", "5k"));
    CHECK(!eq_before("+ 5k", "5k"));
    CHECK(!eq_before("r1 a b 1k +5k", "5k"));
    Database db = load_deck("kw_next_line", {{"main.sp", "* t\n"
                                                         "R1 a b r=\n"
                                                         "+ 5k\n"
                                                         "R2 a b r= $ c\n"
                                                         "* c\n"
                                                         "\n"
                                                         "+ 6k tc1=\n"
                                                         "+ 0.004\n"}});
    CHECK(top_params(db, "r1") == (Pairs{{"r", "5k"}}));
    CHECK(top_params(db, "r2") == (Pairs{{"r", "6k"}, {"tc1", "0.004"}}));
    ParamDef r1 = top_param(db, "r1", 0);
    CHECK(r1.has_num && r1.num == 5e3 && r1.loc.line == 3);
    CHECK(errors(db) == 0);
}

void test_element_params_unique() {
    Database db = load_deck("unique", {{"main.sp", "* t\n"
                                                   "R1 1 0 r=1k r=2k\n"
                                                   "R2 2 0 1k tc1=1 TC1=2\n"
                                                   "M1 d g s b nch 2u 1u l=3u\n"
                                                   "X1 a b inv w=1 W=2 m=2\n"}});
    auto p = [&](const char* name) { return top_params(db, name); };
    CHECK(p("r1") == (Pairs{{"r", "2k"}}));
    CHECK(p("r2") == (Pairs{{"r", "1k"}, {"tc1", "2"}}));
    CHECK(p("m1") == (Pairs{{"w", "1u"}, {"l", "3u"}}));
    CHECK(p("x1") == (Pairs{{"w", "2"}, {"m", "2"}}));
}

void test_alter_in_included_subckt() {
    Database db = load_deck("alter_sub", {{"main.sp", "* t\n"
                                                      ".subckt holder a b\n"
                                                      ".inc 'alt.sp'\n"
                                                      "r9 a b 9\n"
                                                      ".ends\n"
                                                      "x1 1 0 holder\n"
                                                      "r0 1 0 1\n"},
                                          {"alt.sp", "r1 a b 1\n.alter\nr2 a b 2\n"}});
    const Def& holder = top_def(db, "holder");
    CHECK(elem_names(db, holder) == (Strings{"r1", "r2", "r9"}));
    // the marker is ignored: everything stays in the first run
    for (const Element& e : holder.elements) CHECK(e.alter == 0);
    for (const Element& e : db.def(kRoot).elements) CHECK(e.alter == 0);
    CHECK(db.alters.empty());
    Reported error = one_diag(db, "alter_in_subckt");
    CHECK(error.level == Level::Error);
    CHECK(error.at == "alt.sp:2");
}

void test_include_cycle_guard() {
    // top -> a -> b -> a: a parse result that the parser's file reuse
    // can give
    spice::Deck deck;
    auto file = [&](const char* path, const std::vector<std::uint32_t>& includes) {
        auto source = std::make_unique<spice::SourceFile>();
        source->path = path;
        for (std::uint32_t included : includes) {
            spice::Include line;
            line.request = static_cast<std::uint32_t>(deck.includes.size());
            deck.includes.emplace_back().file = included;
            source->root.add(spice::RecordKind::Include, source->root.includes, line);
        }
        deck.files.push_back(std::move(source));
    };
    file("top.sp", {1, 2});
    file("a.sp", {2});
    file("b.sp", {1});
    deck.top_files = {0};
    Database db;
    LoadOptions options;
    options.path = "top.sp";
    LoadError error;
    CHECK(Lowering(deck, db).run(options, error));
    // reported once: `b.sp` is read again from `top.sp`, but its
    // diagnostics are reported on its first visit only
    Reported cycle = one_diag(db, "include_cycle");
    CHECK(cycle.level == Level::Error);
    CHECK(starts_with(cycle.message, "circular include: \"a.sp\" -> \"b.sp\" -> \"a.sp\"."));
}

void test_include_cycles_deterministic() {
    // a -> b -> c -> a, and the top file includes `a` and `c`. The
    // parser reads each file once and does not decide where a cycle
    // closes (that would depend on the order in which the files are
    // read). The walk does, in document order: every load gives the same
    // elements and diagnostics.
    TempDeck deck("cycles_same", {{"main.sp", "* t\n.inc 'a.sp'\n.inc 'c.sp'\n"},
                                  {"a.sp", ".inc 'b.sp'\nra 1 0 1\n"},
                                  {"b.sp", ".inc 'c.sp'\nrb 1 0 1\n"},
                                  {"c.sp", ".inc 'a.sp'\nrc 1 0 1\n"}});
    string dir = deck.dir.string() + "/";
    auto run = [&] {
        Database db = load(deck.main);
        Strings elements;
        for (const Element& e : db.def(kRoot).elements) {
            elements.push_back(string(db.name(e.name)) + " " + at(db, e.loc));
        }
        std::vector<Reported> cycles = diags_of(db, "include_cycle");
        for (Reported& cycle : cycles) cycle.message = replace_all(cycle.message, dir, "");
        return std::make_tuple(elements, cycles, codes(db));
    };
    auto first = run();
    for (int again = 0; again < 19; ++again) CHECK(run() == first);
    auto [elements, cycles, all] = first;
    // main -> a -> b -> c (its include of `a` closes a cycle), then
    // main -> c -> a -> b (its include of `c` closes one; a second read
    // reports nothing again)
    CHECK(elements == (Strings{"rc c.sp:2", "rb b.sp:2", "ra a.sp:2", "rb b.sp:2", "ra a.sp:2",
                               "rc c.sp:2"}));
    CHECK(cycles ==
          (std::vector<Reported>{
              {Level::Error, "c.sp:1",
               "circular include: \"a.sp\" -> \"b.sp\" -> \"c.sp\" -> \"a.sp\". The include of "
               "\"a.sp\" in \"c.sp\" was skipped"}}));
    // `ra`, `rb`, `rc` are read twice at the top level: HSPICE rejects
    // two lines with one name there (golden `elem_dup_name`)
    CHECK(all == (Strings{"title_line", "include_cycle", "duplicate_element", "duplicate_element",
                          "duplicate_element"}));
    // A file that includes itself: one cycle, at its include line.
    Database db = load_deck("cycle_self",
                            {{"main.sp", "* t\nR1 a b 1\n.inc 'main.sp'\nR2 a b 2\n"}});
    CHECK(elem_names(db, db.def(kRoot)) == (Strings{"R1", "R2"}));
    CHECK(one_diag(db, "include_cycle").at == "main.sp:3");
    // A cycle of `.lib` sections of one file: the message names the
    // sections.
    TempDeck sections("cycle_sections", {{"main.sp", "* t\n.lib 'm.lib' tt\n"},
                                         {"m.lib", ".lib tt\n"
                                                   "Rtt a b 1\n"
                                                   ".lib 'm.lib' ff\n"
                                                   ".endl tt\n"
                                                   ".lib ff\n"
                                                   "Rff a b 2\n"
                                                   ".lib 'm.lib' tt\n"
                                                   ".endl ff\n"}});
    db = load(sections.main);
    CHECK(elem_names(db, db.def(kRoot)) == (Strings{"Rtt", "Rff"}));
    Reported cycle = one_diag(db, "include_cycle");
    CHECK(cycle.at == "m.lib:7");
    CHECK(replace_all(cycle.message, sections.dir.string() + "/", "") ==
          "circular include: \"m.lib (section tt)\" -> \"m.lib (section ff)\" -> "
          "\"m.lib (section tt)\". The include of \"m.lib (section tt)\" in "
          "\"m.lib (section ff)\" was skipped");
}

void test_source_lowering() {
    // Golden `src_forms`, `src_ac_phase`, `src_order_ac_first`: the DC
    // value as `dc`, the AC magnitude and phase as `ac` and `acphase`,
    // a function by its name with its arguments only. These decks
    // spell the keywords `DC` and `AC`, so answers show that spelling.
    Database db = load(repo("golden/cases/src_forms/deck.sp"));
    auto p = [&](const char* name) { return top_params(db, name); };
    CHECK(p("v1") == (Pairs{{"DC", "1.2"}}));
    CHECK(p("v2") == (Pairs{{"DC", "1"}, {"PULSE", "0 1 0 1n 1n 5n 10n"}}));
    CHECK(p("v3") == (Pairs{{"DC", "1.2"}, {"AC", "1"}, {"acphase", "0"}}));
    CHECK(p("v4") == (Pairs{{"PULSE", "0 1 0 1n 1n 5n 10n"}}));
    CHECK(p("v5") == (Pairs{{"DC", "2"}}));
    CHECK(p("i1") == (Pairs{{"DC", "1m"}}));
    CHECK(p("v7") == (Pairs{{"PULSE", "0.3 1 0 1n 1n 5n 10n"}}));
    ParamDef dc = top_param(db, "i1", 0);
    CHECK(dc.has_num && dc.num == 1e-3 && dc.loc.line == 8);
    CHECK(errors(db) == 0);

    db = load(repo("golden/cases/src_ac_phase/deck.sp"));
    CHECK(p("v1") == (Pairs{{"DC", "1.2"}, {"AC", "1"}, {"acphase", "45"}}));
    CHECK(p("v2") == (Pairs{{"DC", "0.5"}, {"AC", "2"}, {"acphase", "90"}}));
    db = load(repo("golden/cases/src_order_ac_first/deck.sp"));
    CHECK(p("v1") == (Pairs{{"DC", "0.7"}, {"AC", "1"}, {"acphase", "45"}}));
    ParamDef acphase = top_param(db, "v1", 2);
    CHECK(acphase.has_num && acphase.num == 45.0);

    // Expressions, `key=value`, and a function on `+` lines.
    db = load_deck("sources", {{"main.sp", "* t\n"
                                           "V1 a 0 'vdd/2' AC=1 foo=2\n"
                                           "V2 a 0 SIN(0 1\n"
                                           "+ 1k) $ c\n"
                                           "V3 a 0 PWL(0 0 $ start\n"
                                           "* a comment line\n"
                                           "+ 1n 1)\n"
                                           "V4 a 0\n"}});
    CHECK(p("v1") == (Pairs{{"dc", "vdd/2"}, {"AC", "1"}, {"foo", "2"}}));
    CHECK(p("v2") == (Pairs{{"SIN", "0 1\n+ 1k"}}));
    CHECK(top_param(db, "v2", 0).loc.line == 3);
    // The stored text keeps the `+` markers and comments; answers show
    // it on one line through `param_text`.
    CHECK(param_text(db, top_param(db, "v2", 0)) == "0 1 1k");
    CHECK(text(db, top_param(db, "v3", 0)) == "0 0 $ start\n* a comment line\n+ 1n 1");
    CHECK(param_text(db, top_param(db, "v3", 0)) == "0 0 1n 1");
    CHECK(param_text(db, top_param(db, "v1", 0)) == "vdd/2");
    // A `$` inside quotes is not a comment (golden `rcl_quoted_dollar`,
    // `rcl_quoted_dollar_line`): it stays, with the text after it; a
    // `$` outside quotes starts one, also after a quoted word.
    CHECK(one_line("rval*2 $ c", true) == "rval*2 $ c");
    CHECK(one_line("rval $ c\n+ *2", true) == "rval $ c *2");
    CHECK(one_line("rval\n+ *3", true) == "rval *3");
    CHECK(one_line("0 '0.3 $ c' 1n 1 $ d", false) == "0 '0.3 $ c' 1n 1");
    CHECK(one_line("0 'a' 1n $ it's\n+ 1", false) == "0 'a' 1n 1");
    CHECK(one_line("0 0 $ c\n* it's\n+ 1n 1", false) == "0 0 1n 1");
    // A `*` comment line inside quotes stays on a line of its own
    // (golden `quoted_cmtline`); outside quotes it is passed over.
    CHECK(one_line("a\n* c\n+ *5", true) == "a\n* c\n*5");
    CHECK(one_line("\n* c\n+ a", true) == "\n* c\na");
    CHECK(one_line("0 '0.3\n* c\n+ *1' 1n", false) == "0 '0.3\n* c\n*1' 1n");
    CHECK(one_line("'a' 1n\n* it's\n+ 1", false) == "'a' 1n 1");
    CHECK(quote_fault("a\n* c\n*5") == QuoteFault::CommentLine);
    CHECK(quote_fault("a $ c *2") == QuoteFault::Dollar);
    CHECK(quote_fault("0 'a' 1n 1") == QuoteFault::None);
    const std::vector<std::pair<const char*, bool>> values = {
        {"a\n* c\n+ *5", true},
        {"a $ c\n* d\n+ *5", true},
        {"a $ c\n+ *5", true},
        {"a\n+ *5", true},
        {"0 '0.3\n* c\n+ *1' 1n", false},
        {"'a' 1n\n* it's\n+ 1", false},
        {"'a' $ it's\n+ '1 $ c'", false},
        {"0 0 $ c\n* it's\n+ 1n 1", false},
        {"x*2 $ c", true},
        {"\n* c\n+ a", true},
        {"a\n\n+ *5", true},
        {"a\n   \t\n+ *5", true},
        {"a\n$ c\n+ *5", true},
        {"a\n+\n+ *5", true},
        {"max(1k,\n\n+ 3k)", false},
        {"max(1k,\n$ c\n+ 3k)", false},
        {"max(1k,\n* c\n+ 3k)", false},
        {"'(' x\n* c\n+ 1", false},
        {"0 0.3\n* c\n+ 1n 1", false},
    };
    for (auto [value, quoted] : values) {
        // `quote_fault` does not tell a comment line in parentheses
        // from one in quotes
        QuoteFault raw = raw_quote_fault(value, quoted);
        if (raw == QuoteFault::ParenCommentLine) raw = QuoteFault::CommentLine;
        CHECK(raw == quote_fault(one_line(value, quoted)));
    }
    // Inside quotes, a line that is not a `+` line stays on a line of
    // its own: a blank line (golden `quoted_blank_line`), a line with
    // only spaces and a tab (`quoted_spaces_elem`) and a `$` comment
    // line (`quoted_dollarline_elem`). A `+` line with no text is
    // passed over (`quoted_plus_empty_elem`).
    CHECK(one_line("a\n\n+ *5", true) == "a\n\n*5");
    CHECK(one_line("a\n   \t\n+ *5", true) == "a\n\n*5");
    CHECK(one_line("a\n$ c\n+ *5", true) == "a\n$ c\n*5");
    CHECK(one_line("a\n+\n+ *5", true) == "a *5");
    for (const char* value : {"a\n\n+ *5", "a\n   \t\n+ *5", "a\n$ c\n+ *5"}) {
        CHECK(raw_quote_fault(value, true) == QuoteFault::CommentLine);
    }
    CHECK(raw_quote_fault("a\n+\n+ *5", true) == QuoteFault::None);
    // Inside open parentheses with no quotes, a blank line and a `$`
    // comment line are passed over (golden `paren_blank_call`), and a
    // `*` comment line stays (golden `paren_cmtline_call`). With the
    // parentheses closed, it is passed over (`paren_cmtline_pwl`: the
    // argument text of a source function has no outer parentheses).
    CHECK(one_line("max(1k,\n\n+ 3k)", false) == "max(1k, 3k)");
    CHECK(one_line("max(1k,\n$ c\n+ 3k)", false) == "max(1k, 3k)");
    CHECK(one_line("max(1k,\n* c\n+ 3k)", false) == "max(1k,\n* c\n3k)");
    CHECK(raw_quote_fault("max(1k,\n* c\n+ 3k)", false) == QuoteFault::ParenCommentLine);
    CHECK(one_line("0 0.3\n* c\n+ 1n 1", false) == "0 0.3 1n 1");
    CHECK(raw_quote_fault("0 0.3\n* c\n+ 1n 1", false) == QuoteFault::None);
    // a `(` inside quotes does not count
    CHECK(one_line("'(' x\n* c\n+ 1", false) == "'(' x 1");
    CHECK(raw_quote_fault("'(' x\n* c\n+ 1", false) == QuoteFault::None);
    // No source part: a 0 V source with no parameters (HSPICE manual).
    CHECK(p("v4").empty());
    CHECK(errors(db) == 0);
    // `ac_then_function`: a function with no space in it, after the AC
    // magnitude, is the function (it was the AC phase before).
    db = load_deck("ac_then_function", {{"main.sp", "* t\n"
                                                    "V1 a 0 AC 1 SIN(0,1,1meg)\n"
                                                    "V2 b 0 DC 0 AC 1 PULSE(0,1.8,0,1n,1n,5n,10n)\n"
                                                    "V3 c 0 AC=1 PWL(0,0,1n,1)\n"
                                                    "V4 d 0 PULSE(0 1) AC 1 SIN(0,1,1k)\n"}});
    CHECK(p("v1") == (Pairs{{"SIN", "0,1,1meg"}, {"AC", "1"}}));
    CHECK(p("v2") == (Pairs{{"DC", "0"}, {"PULSE", "0,1.8,0,1n,1n,5n,10n"}, {"AC", "1"}}));
    CHECK(p("v3") == (Pairs{{"PWL", "0,0,1n,1"}, {"AC", "1"}}));
    CHECK(elem_names(db, db.def(kRoot)) == (Strings{"V1", "V2", "V3"}));
    Reported error = one_diag(db, "bad_source");
    CHECK(error.at == "main.sp:5");
    CHECK(contains(error.message, "two transient functions"));
    // `PULSE(...) DC 0.7` is rejected (golden `src_order_fn_first`).
    db = load(repo("golden/cases/src_order_fn_first/deck.sp"));
    CHECK(contains(one_diag(db, "bad_source").message, "Write `DC` first"));
}

void test_rcl_order_lowering() {
    // Golden `res_tc_positional`: the numbers after the value are tc1
    // and tc2.
    Database db = load(repo("golden/cases/res_tc_positional/deck.sp"));
    auto p = [&](const char* name) { return top_params(db, name); };
    CHECK(p("r1") == (Pairs{{"r", "1k"}, {"tc1", "0.004"}}));
    CHECK(p("r2") == (Pairs{{"r", "1k"}, {"tc1", "0.004"}, {"tc2", "1e-5"}}));
    CHECK(p("r3") == p("r1"));
    CHECK(p("r4") == p("r2"));
    // The numbers after a value or a model name keep their text as
    // written: on `+` lines, after a value that `r=` replaces, and
    // after `OFF`, which takes the place of `l`.
    db = load_deck("positional_text", {{"main.sp", "* t\n"
                                                   "R9 a 0 1k\n"
                                                   "+ 4m $ c\n"
                                                   "+ 1e-5\n"
                                                   "R20 a 0 1k 0.004 r=2k\n"
                                                   "M6 d g s b nch off 2u\n"
                                                   "+ 1u\n"
                                                   "M7 d g s b nch w=2u 1u\n"
                                                   "M8 d g s b nch 1u w=2u 3u\n"
                                                   "M9 d g s b nch 1u 'k' w=5u\n"
                                                   "M10 d g s b nch 1u 2u w=5u\n"
                                                   "M11 d g s b nch w=k w=5u\n"
                                                   "D1 a 0 dmod 2 1e-6\n"}});
    CHECK(p("r9") == (Pairs{{"r", "1k"}, {"tc1", "4m"}, {"tc2", "1e-5"}}));
    CHECK(p("r20") == (Pairs{{"r", "2k"}, {"tc1", "0.004"}}));
    CHECK(p("m6") == (Pairs{{"w", "2u"}, {"ad", "1u"}}));
    CHECK(p("m7") == (Pairs{{"w", "1u"}}));
    CHECK(p("m8") == (Pairs{{"l", "1u"}, {"w", "2u"}, {"ad", "3u"}}));
    // the plain numbers come first and then the expressions, and the last stays
    CHECK(p("m9") == (Pairs{{"l", "1u"}, {"w", "k"}}));
    CHECK(p("m10") == (Pairs{{"l", "1u"}, {"w", "5u"}}));
    CHECK(p("m11") == (Pairs{{"w", "k"}}));
    CHECK(p("d1") == (Pairs{{"area", "2"}, {"pj", "1e-6"}}));
    ParamDef tc2 = top_param(db, "r9", 2);
    CHECK(tc2.has_num && tc2.num == 1e-5 && tc2.loc.line == 4);
    // The value after the nodes or the model name keeps its text and its
    // line also on a `+` line and before a `$` comment.
    db = load_deck("value_text", {{"main.sp", "* t\n"
                                              "R1 a b rmod\n"
                                              "+ 2k\n"
                                              "R3 a b\n"
                                              "* c\n"
                                              "+ 1k $ c\n"
                                              "R2 a b 1k$c\n"
                                              "L1 a b\n"
                                              "+ 1n lmod\n"
                                              "C1 a b 1p\n"
                                              "+ 0.004\n"
                                              "R4 a b 2k\n"
                                              "R5 a b 3k\n"}});
    struct Value {
        const char* element;
        const char* key;
        const char* text;
        std::uint32_t line;
    };
    for (const Value& want : {Value{"R1", "r", "2k", 3}, Value{"R3", "r", "1k", 6},
                              Value{"R2", "r", "1k", 7}, Value{"L1", "l", "1n", 9},
                              Value{"C1", "c", "1p", 10}, Value{"R4", "r", "2k", 12}}) {
        ParamDef value = top_param(db, want.element, 0);
        CHECK(db.name(value.name) == want.key);
        CHECK(text(db, value) == want.text && value.loc.line == want.line);
    }
    // Golden `ind_value_model`: L reads "value, then model".
    db = load(repo("golden/cases/ind_value_model/deck.sp"));
    CHECK(top_element(db, "l1").model == sym(db, "lmod"));
    CHECK(p("l1") == (Pairs{{"l", "1n"}}));
    // Golden `res_value_model`, `cap_value_model`: an error that says
    // what HSPICE does.
    for (auto [deck, what] : Pairs{{"res_value_model", "reads the value as a third node"},
                                   {"cap_value_model", "uses a capacitance of 0"}}) {
        db = load(repo("golden/cases/" + deck + "/deck.sp"));
        Reported error = one_diag(db, "value_then_model");
        CHECK(error.level == Level::Error);
        CHECK(error.at == "deck.sp:5");
        CHECK(contains(error.message, what));
    }
    // Golden `mos_digit_model_ref`: a model name that starts with a
    // digit.
    db = load(repo("golden/cases/mos_digit_model_ref/deck.sp"));
    std::vector<Reported> digit = diags_of(db, "digit_first_model");
    CHECK(!digit.empty() && contains(digit[0].message, "`5vnmos`"));
    // A token before the value where a model name goes: a value with a
    // unit, or a name with a character that model names do not have.
    // Comment-only `+` lines (any number) keep the element.
    db = load_deck("model_place", {{"main.sp", "* t\n"
                                               "C1 a b 10pF 0.004\n"
                                               "R1 a b 1kohm r=2k\n"
                                               "R2 a b rmod-1 2k\n"
                                               "R6 a b 1k $X=1\n"
                                               "+ $Y=2\n"
                                               "+ $Z=3\n"
                                               "R7 a b 2k\n"
                                               "M1 d g s b e 5vnmos\n"}});
    CHECK(elem_names(db, db.def(kRoot)) == (Strings{"R6", "R7", "M1"}));
    CHECK(p("r6") == (Pairs{{"r", "1k"}}));
    CHECK(p("m1") == (Pairs{{"l", "5vnmos"}}));
    CHECK(top_element(db, "m1").model == sym(db, "e"));
    digit = diags_of(db, "digit_first_model");
    CHECK(lines_of(db, "digit_first_model") == (Strings{"main.sp:2", "main.sp:3"}));
    CHECK(!digit.empty() &&
          starts_with(digit[0].message, "a capacitor line has `10pF` before its value: R and C "
                                        "take \"model, then value\""));
    Reported bad = one_diag(db, "bad_model_name");
    CHECK(bad.at == "main.sp:4");
    CHECK(contains(bad.message, "`rmod-1`"));
    CHECK(errors(db) == 3);
}

void test_after_end_info() {
    // Golden `after_end`: the lines after `.end` are not read.
    Database db = load(repo("golden/cases/after_end/deck.sp"));
    CHECK(elem_names(db, db.def(kRoot)) == (Strings{"v1", "r1"}));
    CHECK(db.def(kRoot).params.size() == 1);
    CHECK(diags_of(db, "after_end") ==
          (std::vector<Reported>{
              {Level::Info, "deck.sp:6",
               "3 lines after `.end` were not read: they do not join this deck, as in HSPICE. A "
               "second deck after `.end` (HSPICE runs it as a second job) is not loaded"}}));
    // Only comments after `.end`: nothing to say.
    db = load_deck("end_comments", {{"main.sp", "* t\nR1 a b 1\n.end\n* c\n"}});
    CHECK(diags_of(db, "after_end").empty());
    // A `.lib` section after `.end` is read by its `.lib` call; only
    // the other lines are "not read".
    db = load_deck("end_lib", {{"main.sp", "* t\n"
                                           ".lib 'main.sp' tt\n"
                                           "R1 a b p\n"
                                           ".end\n"
                                           ".lib tt\n"
                                           ".param p=3\n"
                                           ".endl tt\n"
                                           "R2 a b 2\n"}});
    CHECK(elem_names(db, db.def(kRoot)) == (Strings{"R1"}));
    CHECK(db.def(kRoot).params.size() == 1);
    CHECK(one_diag(db, "after_end").message ==
          "1 line after `.end` was not read: it does not join this deck, as in HSPICE. A second "
          "deck after `.end` (HSPICE runs it as a second job) is not loaded");
    db = load_deck("end_lib_only",
                   {{"main.sp", "* t\n.lib 'main.sp' tt\n.end\n.lib tt\n.param p=3\n.endl tt\n"}});
    CHECK(diags_of(db, "after_end").empty());
}

// The walk of the includes has the limit of the parser.
void test_include_chain_has_a_limit() {
    std::size_t count = spice::kMaxIncludeDepth + 10;
    Pairs files;
    for (std::size_t k = 0; k < count; ++k) {
        string next = "f" + std::to_string(k + 1) + ".sp";
        files.push_back({"f" + std::to_string(k) + ".sp",
                         "R" + std::to_string(k) + " a b 1\n.inc '" + next + "'\n"});
    }
    files.push_back({"f" + std::to_string(count) + ".sp", "R a b 1\n"});
    Database db = load_deck("include_limit", files);
    CHECK(diags_of(db, "include_limit").size() == 1);
}

void test_non_utf8_warning() {
    // Golden `nonutf8_comment`: the deck is read, with a warning.
    Database db = load(repo("golden/cases/nonutf8_comment/deck.sp"));
    CHECK(elem_names(db, db.def(kRoot)) == (Strings{"v1", "r1"}));
    Reported warning = one_diag(db, "non_utf8");
    CHECK(warning.level == Level::Warning);
    CHECK(warning.at == "deck.sp:2");
    CHECK(contains(warning.message, "private character"));
    // Once per file, also when the file is included twice.
    db = load_deck("non_utf8", {{"main.sp", "* t\n.inc 'a.sp'\n.inc 'a.sp'\n"},
                                {"a.sp", "R\xe9" "1 a b 1\n"}});
    CHECK(one_diag(db, "non_utf8").at == "a.sp:1");
    // One file read for two `.lib` sections: one warning, at the first
    // bad line in a section that was read. A bad byte outside the
    // sections that were read gives none.
    db = load_deck("non_utf8_lib",
                   {{"main.sp", "* t\n.lib 'm.lib' tt\n.lib 'm.lib' ff\n.lib 'n.lib' tt\n"},
                    {"m.lib", ".lib tt\n"
                              "R1 a b 1 $ \xe9\n"
                              ".endl tt\n"
                              ".lib ff\n"
                              "R2 a b 2 $ \xe9\n"
                              ".endl ff\n"},
                    {"n.lib", ".lib tt\n"
                              "R3 a b 3\n"
                              ".endl tt\n"
                              "* \xe9\n"
                              ".lib ff\n"
                              "R4 a b 4\n"
                              ".endl ff\n"}});
    CHECK(one_diag(db, "non_utf8").at == "m.lib:2");
}

void test_lone_cr_warning() {
    // A file with only CR line ends: HSPICE on Windows reads it as one
    // title line, so the loader warns once, at the line the first lone CR
    // ends.
    Database db = load_deck(
        "lone_cr",
        {{"main.sp", "* t\r.model n nmos level=54\rM1 d g 0 0 n l=1u w=1u\rV1 d 0 1\r.end\r"}});
    Reported warning = one_diag(db, "lone_cr");
    CHECK(warning.level == Level::Warning);
    CHECK(warning.at == "main.sp:1");
    CHECK(contains(warning.message, "lone CR"));
    // Once per file, also when the file is included twice.
    db = load_deck("lone_cr_inc", {{"main.sp", "* t\n.inc 'a.sp'\n.inc 'a.sp'\n"},
                                   {"a.sp", "R1 a b 1\rR2 a b 2\n"}});
    CHECK(one_diag(db, "lone_cr").at == "a.sp:1");
    // A `.lib` section: only a lone CR in the section's own lines.
    const string lib = ".lib tt\nR1 a b 1\n.endl tt\n"
                       ".lib ff\nR2 a b 2\rR3 a b 3\n.endl ff\n"
                       ".lib ss\nR4 a b 4\n.endl ss\n";
    db = load_deck("lone_cr_lib",
                   {{"main.sp", "* t\n.lib 'm.lib' tt\n.lib 'm.lib' ss\n"}, {"m.lib", lib}});
    CHECK(lines_of(db, "lone_cr").empty());
    db = load_deck("lone_cr_lib",
                   {{"main.sp", "* t\n.lib 'm.lib' ff\n.lib 'm.lib' ss\n"}, {"m.lib", lib}});
    CHECK(lines_of(db, "lone_cr") == (Strings{"m.lib:5"}));
}

void test_comment_only_plus_at_end_of_file() {
    // A comment-only `+` line that ends the file with no line end after
    // it continues the statement, as with the line end: the statement
    // is kept, with no diagnostic of its own. Each statement comes with
    // the name of its element (none for the `.param`).
    for (auto [body, name] : Pairs{{"R1 a b 1k $X=1\n+ $Y=2", "R1"},
                                   {"X1 a b inv $c\n+ $d", "X1"},
                                   {"V1 a 0 DC 1 $c\n+ $d", "V1"},
                                   {"R1 a b 1k $c\n+", "R1"},
                                   {"R1 a b 1k $c\n+ $d\n+ $e", "R1"},
                                   {".param a=1 $c\n+ $d", ""}}) {
        // CRLF also on every line, not only at the end
        string crlf = replace_all(body, "\n", "\r\n");
        for (const string& deck : {"* t\n" + body, "* t\n" + body + "\n", "* t\r\n" + body + "\r\n",
                                   "* t\n" + crlf, "* t\r\n" + crlf + "\r\n"}) {
            Database db = load_deck("plus_eof", {{"main.sp", deck}});
            // `X1` calls `inv`, which the deck does not define: the
            // hierarchy analysis reports it
            const Strings want = name == "X1" ? Strings{"title_line", "unresolved_subckt"}
                                              : Strings{"title_line"};
            CHECK(codes(db) == want);
            if (name.empty()) {
                CHECK(db.def(kRoot).params.size() == 1);
            } else {
                CHECK(elem_names(db, db.def(kRoot)) == (Strings{name}));
            }
        }
    }
}

void test_param_braces() {
    // Golden `param_braces`, `param_braces_param`: HSPICE rejects
    // `{...}`, and the error says so.
    Database db = load(repo("golden/cases/param_braces/deck.sp"));
    CHECK(lines_of(db, "braces") == (Strings{"deck.sp:2", "deck.sp:4"}));
    for (const Reported& error : diags_of(db, "braces")) {
        CHECK(contains(error.message, "Write the expression in quotes"));
    }
    db = load(repo("golden/cases/param_braces_param/deck.sp"));
    CHECK(diags_of(db, "braces").size() == 1);
    // Also after `DC` and `AC` on a source line, where the parser says
    // that no value follows.
    // Also in the arguments of a source function, in or out of
    // parentheses.
    db = load_deck("braces_source", {{"main.sp", "* t\n"
                                                 "V1 a 0 DC {x}\n"
                                                 "V2 b 0 AC {x}\n"
                                                 "V3 a 0 PULSE({x} 1 0 1n)\n"
                                                 "V4 a 0 SIN(0 1\n"
                                                 "+ {f})\n"
                                                 "V5 a 0 PULSE {x} 1 0 1n\n"
                                                 "V6 a 0 PULSE(0 1 0 1n) $ {x}\n"
                                                 "R1 a b 1\n"}});
    CHECK(lines_of(db, "braces") ==
          (Strings{"main.sp:2", "main.sp:3", "main.sp:4", "main.sp:5", "main.sp:7"}));
    CHECK(diags_of(db, "bad_source").empty());
    CHECK(elem_names(db, db.def(kRoot)) == (Strings{"V6", "R1"}));
    // In quotes too (golden `brace_quoted_param`, `brace_quoted_elem`,
    // `brace_quoted_fn`): HSPICE reads `{a}` there as the name `[a]`
    // and rejects the deck. Each line gets `braces` (they were kept
    // with no diagnostic before, and `'{c}'` read as `c`), also with
    // another error on the line.
    db = load_deck("braces_quoted", {{"main.sp", "* t\n"
                                                 "R2 a b '{c}'\n"
                                                 ".param p='{2}'\n"
                                                 "V5 a 0 PWL(0 0 1n '{x}')\n"
                                                 "V7 a 0 PWL(0 0 1n '{x}') PULSE(0 1)\n"
                                                 "R8 a b 1\n"}});
    CHECK(codes(db) == (Strings{"title_line", "braces", "braces", "braces", "braces"}));
    CHECK(elem_names(db, db.def(kRoot)) == (Strings{"R8"}));
    CHECK(db.def(kRoot).params.empty());
}

void test_braces_quoted_golden() {
    // Golden `brace_quoted_param`, `brace_quoted_elem`,
    // `brace_quoted_fn`, `brace_fn_unquoted`: HSPICE aborts on `{a}`
    // inside quotes in all three places, as on `{a}` without quotes.
    // One `braces` Error at the line, which is skipped: no value for
    // it, never a number.
    struct Case {
        const char* deck;
        const char* line;
        Strings elements;
        std::size_t params;
    };
    for (const Case& want : {Case{"brace_quoted_param", "deck.sp:2", {"v1", "R1"}, 0},
                             Case{"brace_quoted_elem", "deck.sp:4", {"v1"}, 1},
                             Case{"brace_quoted_fn", "deck.sp:4", {"r1"}, 1},
                             Case{"brace_fn_unquoted", "deck.sp:4", {"r1"}, 1}}) {
        Database db = load(repo(string("golden/cases/") + want.deck + "/deck.sp"));
        Reported error = one_diag(db, "braces");
        CHECK(error.level == Level::Error);
        CHECK(error.at == want.line);
        CHECK(contains(error.message, "also inside quotes"));
        CHECK(errors(db) == 1);
        CHECK(elem_names(db, db.def(kRoot)) == want.elements);
        CHECK(db.def(kRoot).params.size() == want.params);
    }
    // Golden `brace_quoted_temp`, `brace_temp`: HSPICE aborts on `{a}`
    // in a `.temp` value too, in quotes or not. The line gets `braces`
    // (the temperature was lost with no diagnostic before), and it
    // gives no temperature.
    for (string deck : {"brace_quoted_temp", "brace_temp"}) {
        Database db = load(repo("golden/cases/" + deck + "/deck.sp"));
        CHECK(one_diag(db, "braces").at == "deck.sp:3");
        CHECK(errors(db) == 1);
        CHECK(db.temps.empty());
        CHECK(elem_names(db, db.def(kRoot)) == (Strings{"v1", "R1"}));
    }
    // Braces in a parameter of a D, Q or M line, or in another analysis
    // command, also give `braces`, not the error that the failed
    // parameter causes (`D1` gave `node_count`: the failed `area=`
    // read as a node).
    Database db = load_deck("braces_shape", {{"main.sp", "* t\n"
                                                         ".model dmod d\n"
                                                         "D1 a k dmod area='{a}'\n"
                                                         "D2 a k dmod area={a}\n"
                                                         "Q1 c b e qmod area='{a}'\n"
                                                         "M1 d g s b nch l='{a}'\n"
                                                         "M2 d g s b nch 1u w='{a}'\n"
                                                         ".tran 1n '{a}'\n"
                                                         ".tran 1n 2n\n"
                                                         "R8 a b 1\n"}});
    CHECK(lines_of(db, "braces") == (Strings{"main.sp:3", "main.sp:4", "main.sp:5", "main.sp:6",
                                             "main.sp:7", "main.sp:8"}));
    CHECK(errors(db) == 6);
    CHECK(elem_names(db, db.def(kRoot)) == (Strings{"R8"}));
    // `brace_quoted_param`: no `p` (nor `a`, on the same line), so the
    // `p` of R1 has no value.
    db = load(repo("golden/cases/brace_quoted_param/deck.sp"));
    for (const ParamDef& p : db.def(kRoot).params) CHECK(p.name != sym(db, "p"));
    // A `{` on a `+` line after a `$` comment line (the lowering passed
    // over `*` comment lines only, so it gave `syntax_error`), and in
    // quotes after a `*` comment line.
    db = load_deck("braces_dollar_line", {{"main.sp", "* t\n"
                                                      "R6 a b 1k\n"
                                                      "$ c\n"
                                                      "+ m={x}\n"
                                                      "R7 a b 1k\n"
                                                      "* c\n"
                                                      "$ d\n"
                                                      "+ m='{x}'\n"
                                                      "R8 a b 1\n"}});
    CHECK(lines_of(db, "braces") == (Strings{"main.sp:2", "main.sp:5"}));
    CHECK(diags_of(db, "syntax_error").empty());
    CHECK(diags_of(db, "trailing_text").empty());
}

void test_pwl_repeat_golden() {
    // Golden `pwl_repeat`, `pwl_repeat_td`, `pwl_td`: HSPICE accepts
    // `R`, `R=0 TD=1n` and `TD=1n` after the `)` of a PWL (`R` gave
    // `trailing_text` and lost V1 before). `R` alone is `R=0` (repeat
    // time 0 in `.option list` for both); the PWL keeps its points.
    // Golden `pwl_repeat_noparen`, `pwl_repeat_key_bare`, `pwl_ac_r`:
    // `R` is the repeat flag also after PWL values with no parentheses,
    // after `R=1n` (the last one wins), and after the AC magnitude.
    const std::vector<std::pair<string, Pairs>> cases = {
        {"pwl_repeat", {{"PWL", "0 0.3 1n 1"}, {"R", "number 0"}}},
        {"pwl_repeat_td", {{"PWL", "0 0.3 1n 1"}, {"R", "0"}, {"TD", "1n"}}},
        {"pwl_td", {{"PWL", "0 0.3 1n 1"}, {"TD", "1n"}}},
        // `R` is the repeat flag, not a fifth argument
        {"pwl_repeat_noparen", {{"PWL", "0 0.3 1n 1"}, {"R", "number 0"}}},
        // `R=1n R`: the bare `R` wins (repeat delay 0)
        {"pwl_repeat_key_bare", {{"PWL", "0 0.3 1n 1"}, {"R", "number 0"}}},
        // `AC 1 R`: `R` is the repeat flag, not the AC phase (phase 0)
        {"pwl_ac_r", {{"PWL", "0 0.3 1n 1"}, {"AC", "1"}, {"R", "number 0"}}},
        // `R=1n` before the last time point: repeat delay 1n
        {"pwl_repeat_key_mid", {{"PWL", "0 0.3 1n 1 2n 0.5"}, {"R", "1n"}}},
        // `R=1n R`: the last one wins (repeat delay 0)
        {"pwl_repeat_key_bare_mid", {{"PWL", "0 0.3 1n 1 2n 0.5"}, {"R", "number 0"}}},
    };
    for (const auto& [deck, want] : cases) {
        Database db = load(repo("golden/cases/" + deck + "/deck.sp"));
        CHECK(codes(db) == (Strings{"title_line", "analysis_commands"}));
        CHECK(elem_names(db, db.def(kRoot)) == (Strings{"V1", "r1"}));
        CHECK(top_params(db, "v1") == want);
    }
    Database db = load(repo("golden/cases/pwl_repeat/deck.sp"));
    ParamDef repeat = top_param(db, "v1", 1);
    CHECK(repeat.has_num && repeat.num == 0.0 && repeat.loc.line == 3);
}

void test_pwl_points_golden() {
    // Golden `pwl_r_param_last`: a parameter named `r` as the last word
    // of a PWL with no parentheses is the repeat flag (repeat delay 0),
    // not the value of `.param r=2`, and HSPICE warns about the last
    // time point, which has no value. Golden `pwl_repeat_key_only`:
    // `R=` at the last time point drops the repeat, with a warning.
    // The values and `R` are kept as written, with a Warning (there
    // was no diagnostic before).
    struct Case {
        const char* deck;
        const char* code;
        const char* line;
        Pairs params;
    };
    for (const Case& want :
         {Case{"pwl_r_param_last", "pwl_odd_values", "deck.sp:4",
               {{"PWL", "0 0.3 1n"}, {"r", "number 0"}}},
          Case{"pwl_repeat_key_only", "pwl_repeat_dropped", "deck.sp:3",
               {{"PWL", "0 0.3 1n 1"}, {"R", "1n"}}}}) {
        Database db = load(repo(string("golden/cases/") + want.deck + "/deck.sp"));
        CHECK(codes(db) == (Strings{"title_line", want.code, "analysis_commands"}));
        Reported warning = one_diag(db, want.code);
        CHECK(warning.level == Level::Warning);
        CHECK(warning.at == want.line);
        CHECK(elem_names(db, db.def(kRoot)) == (Strings{"V1", "r1"}));
        CHECK(top_params(db, "v1") == want.params);
    }
    // Golden `pulse_r_noparen`: after PULSE values with no parentheses,
    // `R` is a fifth argument (HSPICE rejects the deck because no
    // parameter `r` exists; the queries report an unknown parameter
    // when they evaluate it).
    Database db = load(repo("golden/cases/pulse_r_noparen/deck.sp"));
    CHECK(codes(db) == (Strings{"title_line", "analysis_commands"}));
    CHECK(top_params(db, "v1") == (Pairs{{"PULSE", "0 1 0 1n R"}}));
    // Forms that were not probed: an odd count in parentheses, on an I
    // line, and `R=` after the last time point give the Warning. No
    // Warning: an even count, `R=` before the last point, an `R` that
    // is not a plain number, and `R` or `TD=` inside the parentheses
    // (not values).
    db = load_deck("pwl_points", {{"main.sp", "* t\n"
                                              "V1 a 0 PWL(0 0 1n)\n"
                                              "I2 a 0 pwl 0 0 1n 1 2n\n"
                                              "V3 a 0 PWL(0 0 1n 1) R=2n\n"
                                              "V4 a 0 PWL(0,0,1n,1)\n"
                                              "V5 a 0 PWL(0 0 1n 1 2n 0) R=1n\n"
                                              "V6 a 0 PWL(0 0 1n 1) R='x'\n"
                                              "V7 a 0 PWL(0 0 1n 1 R TD=1n)\n"
                                              "V8 a 0 PWL(0 0 1n '2 * 3') R\n"}});
    CHECK(lines_of(db, "pwl_odd_values") == (Strings{"main.sp:2", "main.sp:3"}));
    CHECK(lines_of(db, "pwl_repeat_dropped") == (Strings{"main.sp:4"}));
    CHECK(db.diags.size() == 4);
}

void test_pwl_values_words() {
    using Words = std::vector<std::string_view>;
    CHECK(pwl_values("0 0.3 1n 1") == (Words{"0", "0.3", "1n", "1"}));
    CHECK(pwl_values("0,0, 1n ,1") == (Words{"0", "0", "1n", "1"}));
    CHECK(pwl_values("0 '1 + 2' 1n (3)") == (Words{"0", "'1 + 2'", "1n", "(3)"}));
    CHECK(pwl_values("0 0 1n 1 r td=1n") == (Words{"0", "0", "1n", "1"}));
    CHECK(pwl_values("0 0 1n 1 TD=1n") == (Words{"0", "0", "1n", "1"}));
    CHECK(pwl_values("0 'a=b' 1n") == (Words{"0", "'a=b'", "1n"}));
    CHECK(pwl_values("0 'x") == (Words{"0", "'x"}));
    CHECK(pwl_values("").empty());
}

void test_end_text_golden() {
    // Golden `end_quoted_arg`, `end_kv_arg`: `.end 'x'` and `.end x=1`
    // end the first deck, as `.end` does. They gave `trailing_text`
    // before, and the second deck's v2 and r2 joined the first.
    for (string deck : {"end_quoted_arg", "end_kv_arg"}) {
        Database db = load(repo("golden/cases/" + deck + "/deck.sp"));
        CHECK(codes(db) == (Strings{"title_line", "analysis_commands", "after_end"}));
        CHECK(lines_of(db, "after_end") == (Strings{"deck.sp:5"}));
        CHECK(elem_names(db, db.def(kRoot)) == (Strings{"v1", "r1"}));
    }
}

void test_braces_output_golden() {
    // Golden `brace_print`, `brace_probe`, `brace_probe_quoted`: HSPICE
    // ignores a `.print` or `.probe` output with `{...}`, with a
    // warning, and runs the deck: the Warning `braces_output`, no
    // Error (`.probe v('{a}')` gave the Error `braces` before, and
    // `.probe v({a})` only the Info). Golden `brace_meas`: HSPICE
    // aborts on `{...}` in a `.meas`: the Error `braces` (only the
    // Info before).
    struct Case {
        const char* deck;
        const char* code;
        Level level;
    };
    for (const Case& want : {Case{"brace_print", "braces_output", Level::Warning},
                             Case{"brace_probe", "braces_output", Level::Warning},
                             Case{"brace_probe_quoted", "braces_output", Level::Warning},
                             Case{"brace_meas", "braces", Level::Error}}) {
        Database db = load(repo(string("golden/cases/") + want.deck + "/deck.sp"));
        Reported found = one_diag(db, want.code);
        CHECK(found.level == want.level && found.at == "deck.sp:6");
        CHECK(errors(db) == (want.level == Level::Error ? 1u : 0u));
        CHECK(elem_names(db, db.def(kRoot)) == (Strings{"v1", "r1"}));
    }
    // Every analysis command but `.print` and `.probe` fails on a brace,
    // also where its tokens read (not probed except `.temp`, `.meas`).
    Database db = load_deck("braces_commands", {{"main.sp", "* t\n"
                                                            ".tran 1n {a}\n"
                                                            ".dc v1 0 '{a}' 1\n"
                                                            ".measure tran m2 avg v({a})\n"
                                                            ".print tran v(a) $ {a}\n"
                                                            ".probe v({a})\n"
                                                            ".print\n"
                                                            "+ v('{a}')\n"
                                                            "R1 a b 1\n"}});
    CHECK(lines_of(db, "braces") == (Strings{"main.sp:2", "main.sp:3", "main.sp:4"}));
    CHECK(lines_of(db, "braces_output") == (Strings{"main.sp:6", "main.sp:7"}));
}

void test_cl_tc_positional_golden() {
    // Golden `cl_tc_positional`: the numbers after a C or L value are
    // TC1, then TC2, with or without a model name; for L the model name
    // comes after the value.
    Database db = load(repo("golden/cases/cl_tc_positional/deck.sp"));
    CHECK(errors(db) == 0);
    const Def& top = db.def(kRoot);
    // the value as `c` or `l`, then `tc1` and `tc2` as written
    auto tcs = [](const char* key, const char* value, std::size_t count) {
        Pairs params = {{key, value}, {"tc1", "0.004"}, {"tc2", "1e-5"}};
        params.resize(1 + count);
        return params;
    };
    struct Case {
        const char* element;
        const char* model; // empty: no model
        Pairs params;
    };
    for (const Case& want : {Case{"c1", "cmod", tcs("c", "1p", 1)},
                             Case{"c2", "", tcs("c", "1p", 1)},
                             Case{"c3", "cmod", tcs("c", "1p", 2)},
                             Case{"c4", "", tcs("c", "1p", 2)},
                             Case{"c5", "cmod", tcs("c", "1p", 1)},
                             Case{"c6", "", tcs("c", "1p", 2)},
                             Case{"c7", "", tcs("c", "1p", 0)},
                             Case{"l1", "lmod", tcs("l", "1n", 1)},
                             Case{"l2", "", tcs("l", "1n", 1)},
                             Case{"l3", "lmod", tcs("l", "1n", 2)},
                             Case{"l4", "", tcs("l", "1n", 2)},
                             Case{"l5", "lmod", tcs("l", "1n", 1)},
                             Case{"l6", "", tcs("l", "1n", 2)},
                             Case{"l7", "", tcs("l", "1n", 0)}}) {
        const Element& e = element(db, top, want.element);
        CHECK((e.model == kNoSym ? "" : db.name(e.model)) == want.model);
        CHECK(params(db, top, e) == want.params);
    }
    ParamDef tc1 = top_param(db, "c4", 1);
    ParamDef tc2 = top_param(db, "c4", 2);
    CHECK(tc1.has_num && tc1.num == 0.004 && tc2.has_num && tc2.num == 1e-5);
}

void test_src_fn_dc_more_golden() {
    // Golden `src_fn_dc_more`, `src_fn_dc_more_noparen`: HSPICE rejects
    // `DC` after a function, with or without parentheses, as in
    // `src_order_fn_first`. V1 is skipped with one `bad_source` Error
    // that says why.
    for (string deck : {"src_fn_dc_more", "src_fn_dc_more_noparen"}) {
        Database db = load(repo("golden/cases/" + deck + "/deck.sp"));
        CHECK(errors(db) == 1);
        Reported error = one_diag(db, "bad_source");
        CHECK(error.level == Level::Error);
        CHECK(error.at == "deck.sp:3");
        CHECK(contains(error.message, "a transient function comes before `DC`"));
        CHECK(elem_names(db, db.def(kRoot)) == (Strings{"r1"}));
    }
}

void test_after_end_second_deck_golden() {
    // Golden `after_end_second_deck`: a complete deck after `.end`
    // runs as a second job in HSPICE. The first job has only the
    // first deck (r1 = 1k), and the queries describe the first job.
    Database db = load(repo("golden/cases/after_end_second_deck/deck.sp"));
    CHECK(elem_names(db, db.def(kRoot)) == (Strings{"v1", "r1"}));
    Reported info = one_diag(db, "after_end");
    CHECK(info.at == "deck.sp:5");
    CHECK(starts_with(info.message, "4 lines after `.end` were not read"));
    CHECK(contains(info.message, "second job"));
    for (const Diag& d : db.diags) CHECK(d.level == Level::Info);
}

void test_end_in_include_golden() {
    // Golden `end_in_include`: HSPICE ignores a `.end` in an included
    // file, warns, and reads the lines after it (r2) and after the
    // `.include` (r3). The loader does the same, with a Warning at the
    // `.end` line.
    Database db = load(repo("golden/cases/end_in_include/deck.sp"));
    CHECK(elem_names(db, db.def(kRoot)) == (Strings{"v1", "r1", "r2", "r3"}));
    Reported warning = one_diag(db, "end_in_include");
    CHECK(warning.level == Level::Warning);
    CHECK(warning.at == "inc.sp:2");
    CHECK(contains(warning.message, "HSPICE ignores"));
    CHECK(codes(db) == (Strings{"title_line", "analysis_commands", "end_in_include"}));
    // In line order with the other diagnostics of the file, once for a
    // file included twice, and also in a `.subckt` body.
    db = load_deck("end_in_include", {{"main.sp", "* t\n.inc 'inc.sp'\n.inc 'inc.sp'\n"},
                                      {"inc.sp", "R1 a b {x}\n"
                                                 ".end\n"
                                                 ".subckt s{0} a\n"
                                                 ".subckt s a\n"
                                                 ".end\n"
                                                 ".ends\n"
                                                 "R2 a b {y}\n"}});
    Pairs found;
    for (const Diag& d : db.diags) {
        string code = d.code;
        if (code == "title_line" || code == "duplicate_subckt") continue;
        found.push_back({code, at(db, d.loc)});
    }
    CHECK(found == (Pairs{{"braces", "inc.sp:1"},
                          {"end_in_include", "inc.sp:2"},
                          {"braces", "inc.sp:3"},
                          {"end_in_include", "inc.sp:5"},
                          {"braces", "inc.sp:7"}}));
}

void test_block_recovery_stops_at_end() {
    // The skip of a failed `.subckt` does not pass the `.end` of the top
    // file: R3 is not loaded, and the lines after `.end` get the
    // `after_end` Info. With no `.ends` before the `.end`, only the
    // failed line is skipped, so R1 is read at the top level (as for a
    // failed block with no `.ends` at all; golden/NOTES.md "Choices not
    // probed").
    Database db = load_deck(
        "block_end", {{"main.sp", "* t\n.subckt\nR1 a b 1\n.end\nR2 a b 2\n.ends\nR3 a b 3\n"}});
    CHECK(elem_names(db, db.def(kRoot)) == (Strings{"R1"}));
    Reported info = one_diag(db, "after_end");
    CHECK(info.at == "main.sp:4");
    CHECK(starts_with(info.message, "3 lines after `.end`"));
}

void test_include_cycle_canonical_paths() {
    // `main.sp` -> `sub/b.sp` -> `../main.sp` is a cycle: the paths
    // are compared after `..` and links are resolved (each spelling
    // was a new file before, until "File name too long", and the
    // statements were read many times).
    Database db = load_deck("cycle_canonical",
                            {{"main.sp", "* t\n.include 'sub/b.sp'\nR1 a b 1\n"},
                             {"sub/b.sp", "R2 a b 2\n.include '../main.sp'\n"}});
    CHECK(elem_names(db, db.def(kRoot)) == (Strings{"R2", "R1"}));
    CHECK(one_diag(db, "include_cycle").at == "b.sp:2");
    CHECK(codes(db) == (Strings{"title_line", "include_cycle"}));
    CHECK(db.distinct_files == 2);
}

void test_rcl_keyword_first_spelling() {
    // The name of the R/C/L value keeps the first spelling of its
    // keyword on the line, not the spelling of the winning (last) one.
    Database db = load_deck("kw_first", {{"main.sp", "* t\n"
                                                     "R1 a b R=1k r=2k\n"
                                                     "C1 a b C='x' c='2*x'\n"
                                                     "L1 a b lmod L = 1n\n"
                                                     "+ l=2n\n"}});
    CHECK(top_params(db, "r1") == (Pairs{{"R", "2k"}}));
    CHECK(top_params(db, "c1") == (Pairs{{"C", "2*x"}}));
    CHECK(top_params(db, "l1") == (Pairs{{"L", "2n"}}));
}

void test_repeated_include() {
    // Golden `inc_twice`, `lib_twice`: the second read of the same
    // definition is a duplicate. The message names both include lines,
    // not the same file:line twice.
    struct Case {
        string deck;
        string file;
        string def_at;
    };
    for (const Case& want : {Case{"inc_twice", "sub.inc", "sub.inc:2"},
                             Case{"lib_twice", "m.lib", "m.lib:3"}}) {
        string dir = repo("golden/cases/" + want.deck + "/");
        Database db = load(dir + "deck.sp");
        Reported dup = one_diag(db, "duplicate_subckt");
        CHECK(dup.level == Level::Error);
        CHECK(dup.at == want.def_at);
        string message = replace_all(dup.message, dir, "");
        CHECK(contains(message, "\"" + want.file +
                                    "\" is read twice: through the include line at deck.sp:2 and "
                                    "again through the include line at deck.sp:4 ("));
        CHECK(!contains(message, want.def_at));
    }
    // Golden `inc_twice_params`: the same `.model` card read twice.
    string dir = repo("golden/cases/inc_twice_params/");
    Database db = load(dir + "deck.sp");
    Reported dup = one_diag(db, "duplicate_model");
    CHECK(dup.at == "params.inc:3");
    CHECK(contains(replace_all(dup.message, dir, ""),
                   "duplicated model definition `rmod` (\"params.inc\" is read twice: through the "
                   "include line at deck.sp:2 and again through the include line at deck.sp:4 ("));
    // A file read only for its `.param` lines: no error (golden
    // `inc_twice_param_only`), and the second read is the last
    // definition.
    db = load(repo("golden/cases/inc_twice_param_only/deck.sp"));
    CHECK(errors(db) == 0);
    // Nested: `a.sp` (included twice) includes `sub.sp`. The message
    // names only the include lines where the two reads differ: the two
    // lines of main.sp, not a.sp:2 twice.
    TempDeck nested("nested_twice", {{"main.sp", "* t\n.inc 'a.sp'\n.inc 'a.sp'\n"},
                                     {"a.sp", "R1 a b 1\n.inc 'sub.sp'\n"},
                                     {"sub.sp", ".subckt cell a b\nR1 a b 1\n.ends\n"}});
    db = load(nested.main);
    dup = one_diag(db, "duplicate_subckt");
    CHECK(dup.at == "sub.sp:1");
    string message = replace_all(dup.message, nested.dir.string() + "/", "");
    CHECK(contains(message, "\"sub.sp\" is read twice: through the include line at main.sp:2 and "
                            "again through the include line at main.sp:3 ("));
    CHECK(!contains(message, "a.sp:2"));
    // Include chains of different lengths: `a.sp` is read by main.sp:2,
    // and again by b.sp:1, which main.sp:3 reads.
    TempDeck chains("chain_lengths", {{"main.sp", "* t\n.inc 'a.sp'\n.inc 'b.sp'\n"},
                                      {"a.sp", ".subckt cell a b\nR1 a b 1\n.ends\n"},
                                      {"b.sp", ".inc 'a.sp'\n"}});
    db = load(chains.main);
    message = replace_all(one_diag(db, "duplicate_subckt").message, chains.dir.string() + "/", "");
    CHECK(contains(message, "\"a.sp\" is read twice: through the include line at main.sp:2 and "
                            "again through the include lines at main.sp:3 and b.sp:1 ("));
    // Two definitions on different lines: the message names the first
    // one, not include lines.
    db = load_deck("two_defs", {{"main.sp", "* t\n.subckt c a\n.ends\n.subckt c a\n.ends\n"}});
    CHECK(contains(one_diag(db, "duplicate_subckt").message, "(the first is at "));
    // Two chains that share an include line in the middle: `x.sp` is
    // read by main.sp:2 and by y.sp:1 (main.sp:3); each read of x.sp
    // reads z.sp at x.sp:1. Only the lines where they differ are named.
    TempDeck shared("shared_middle", {{"main.sp", "* t\n.inc 'x.sp'\n.inc 'y.sp'\n"},
                                      {"x.sp", ".inc 'z.sp'\n"},
                                      {"y.sp", ".inc 'x.sp'\n"},
                                      {"z.sp", ".model m r\n"}});
    db = load(shared.main);
    message = replace_all(one_diag(db, "duplicate_model").message, shared.dir.string() + "/", "");
    CHECK(contains(message, "\"z.sp\" is read twice: through the include line at main.sp:2 and "
                            "again through the include lines at main.sp:3 and y.sp:1 ("));
}

void test_duplicate_model() {
    // Two `.model` cards with one name in one scope (any letter case),
    // on different lines. Not probed: HSPICE aborts on the same card
    // read twice (golden `inc_twice_params`, in `repeated_include`), and
    // this gets the same error. Other scopes and `.alter` blocks do not
    // count.
    TempDeck deck("two_models", {{"main.sp", "* t\n"
                                             ".model m r\n"
                                             ".model M r\n"
                                             ".subckt s a\n"
                                             ".model m r\n"
                                             ".ends\n"
                                             "R1 a b 1\n"
                                             ".alter\n"
                                             ".model m r\n"}});
    Database db = load(deck.main);
    Reported dup = one_diag(db, "duplicate_model");
    CHECK(dup.level == Level::Error);
    CHECK(dup.at == "main.sp:3");
    CHECK(replace_all(dup.message, deck.dir.string() + "/", "") ==
          "duplicated model definition `m` (the first is at main.sp:2): HSPICE rejects this "
          "deck. Queries use the first definition");
}

void test_connect_statements() {
    // In the level that holds them, in document order, with their `.alter`
    // block and whether they are in an `.if` branch; the `.if` blocks of
    // the parent are not open in a body. A name gets the spelling of its
    // first appearance, which can be a `.connect` line.
    Database db = load_deck("connect", {{"main.sp", "* t\n"
                                                    ".connect Aa b\n"
                                                    "R1 aa b 1\n"
                                                    ".if (1)\n"
                                                    ".subckt s p q\n"
                                                    ".connect p n\n"
                                                    "R1 n q 1\n"
                                                    ".ends\n"
                                                    ".connect c d\n"
                                                    ".endif\n"
                                                    ".connect e f\n"
                                                    "X1 aa b s\n"
                                                    ".alter\n"
                                                    ".connect aa e\n"}});
    CHECK(connects(db, db.def(kRoot)) == (std::vector<ConnectLine>{{"Aa", "b", 2, 0, false},
                                                                   {"c", "d", 9, 0, true},
                                                                   {"e", "f", 11, 0, false},
                                                                   {"Aa", "e", 14, 1, false}}));
    CHECK(connects(db, top_def(db, "s")) == (std::vector<ConnectLine>{{"p", "n", 6, 0, false}}));
    // `c`, `d`, `e` and `f` are on no element line (and the `.if` branch
    // is taken).
    Strings connect_diags;
    for (const Diag& d : db.diags) {
        if (string(d.code).rfind("connect", 0) == 0) {
            connect_diags.push_back(string(d.code) + " " + std::to_string(d.loc.line));
        }
    }
    CHECK(connect_diags == (Strings{"connect_unused 9", "connect_unused 11"}));
}

void test_connect_forms() {
    // The forms that the manual forbids or that join nothing: each one
    // diagnostic, at its line (decks of `scripts/hspice_kit/connect`). Two
    // ports are an Error of the checks of the rejected forms, on instance
    // paths only (`unused` has no instance); a statement of an `.alter`
    // block, which answers do not apply, gets none.
    Database db = load_deck("connect_forms", {{"main.sp", "* t\n"
                                                          ".subckt s p q\n"
                                                          ".connect p q\n"
                                                          ".connect n n\n"
                                                          ".connect n x1.m\n"
                                                          "R1 n q 1\n"
                                                          ".ends\n"
                                                          ".connect 0 GND\n"
                                                          ".connect a\n"
                                                          "X1 a b s\n"
                                                          ".subckt unused u v\n"
                                                          ".connect u v\n"
                                                          ".ends\n"
                                                          ".alter\n"
                                                          ".connect c c\n"
                                                          ".connect c y.z\n"
                                                          ".connect a b\n"}});
    CHECK(diags_of(db, "connect_ports") ==
          (std::vector<Reported>{
              {Level::Error, "main.sp:3",
               "`.connect p q` joins two ports of subckt `s`, which makes the definition repeat "
               "a port: HSPICE rejects the deck (\"subcircuit definition has duplicate node\", "
               "deck `connect_two_ports` of `scripts/hspice_kit/connect`). Answers still join "
               "the two ports into one net"}}));
    // counted in the note of the expanded totals
    CHECK(db.hier.expanded_note.find("caveat: 1 `.connect` statement on instance paths joins "
                                     "two ports of its subckt") != string::npos);
    std::vector<Reported> same = diags_of(db, "connect_same_node");
    CHECK(lines_of(db, "connect_same_node") == (Strings{"main.sp:4", "main.sp:8"}));
    for (const Reported& warning : same) CHECK(warning.level == Level::Warning);
    CHECK(same.size() == 2 &&
          same[1].message ==
              "`.connect` of a node to itself at the top level: it joins nothing, and answers "
              "ignore it, as HSPICE does (decks `connect_same_node`, `connect_case` of "
              "`scripts/hspice_kit/connect`). Line: `.connect 0 GND`");
    CHECK(one_diag(db, "connect_hier_name").message ==
          "`.connect` names `x1.m`, a name with a `.` in subckt `s`: the HSPICE manual allows "
          "only nodes of one level (the main circuit or one subckt), and HSPICE joins nothing "
          "for `.connect m x1.n` at the top level, with no message (deck `connect_hier_name` of "
          "`scripts/hspice_kit/connect`). Answers read `x1.m` as a node name of this level, as "
          "written, so they join it only when an element line of this level names it. Line: "
          "`.connect n x1.m`");
    CHECK(diags_of(db, "connect_form") ==
          (std::vector<Reported>{
              {Level::Error, "main.sp:9",
               "`.connect` takes two node names (`.connect node1 node2`), but this line has one "
               "node name. The statement was skipped. Line: `.connect a`"}}));
}

} // namespace

int main() {
    test_include_inside_subckt_belongs_to_def();
    test_duplicate_first_is_active();
    test_nested_definitions();
    test_element_lowering();
    test_alter_flags();
    test_options_globals_temps();
    test_mosfet_node_count();
    test_funcs_and_macro();
    test_twice_included_file_reports_once();
    test_diagnostics_in_document_order();
    test_temp_decks_are_removed();
    test_interner_single_copy();
    test_builtin_names_take_deck_spelling();
    test_keyword_value_text();
    test_key_value_next_line();
    test_element_params_unique();
    test_alter_in_included_subckt();
    test_include_cycle_guard();
    test_include_cycles_deterministic();
    test_source_lowering();
    test_rcl_order_lowering();
    test_after_end_info();
    test_include_chain_has_a_limit();
    test_non_utf8_warning();
    test_lone_cr_warning();
    test_comment_only_plus_at_end_of_file();
    test_param_braces();
    test_braces_quoted_golden();
    test_pwl_repeat_golden();
    test_pwl_points_golden();
    test_pwl_values_words();
    test_end_text_golden();
    test_braces_output_golden();
    test_cl_tc_positional_golden();
    test_src_fn_dc_more_golden();
    test_after_end_second_deck_golden();
    test_end_in_include_golden();
    test_block_recovery_stops_at_end();
    test_include_cycle_canonical_paths();
    test_rcl_keyword_first_spelling();
    test_repeated_include();
    test_duplicate_model();
    test_connect_statements();
    test_connect_forms();
    return test_result("lower tests");
}
