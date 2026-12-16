// Tests of the resolution of parameters on small decks written here: which
// definition of a name wins, the texts of the reasons, the limits of one
// call, the `.if` conditions, and the work of a call, which must grow
// linearly with the deck (the tests of `query/src/params/tests.rs`).
//
// The decks named at the checks are golden cases, measured on HSPICE.
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include "check.h"
#include "query/load.h"
#include "query/params/budget.h"
#include "query/params/cond.h"
#include "query/params/format.h"
#include "query/params/reasons.h"
#include "query/params/resolver.h"
#include "query/show.h"
#include "text/chars.h"

namespace {

namespace fs = std::filesystem;
using namespace spice::query;
using std::string;
using std::string_view;
using std::to_string;

// ------------------------------------------------------------------ decks

// Loads `text` as the deck of the test `name` (in a temporary folder,
// which is removed after the load)
Database load_text(const string& name, const string& text) {
    const fs::path dir = fs::temp_directory_path() / ("spice_params_tests_" + name);
    fs::remove_all(dir);
    fs::create_directories(dir);
    LoadOptions options;
    options.path = (dir / "main.sp").string();
    std::ofstream(options.path, std::ios::binary) << text;
    Database db;
    LoadError error;
    CHECK(load(options, db, error));
    fs::remove_all(dir);
    return db;
}

// The scopes of the instance path `path` of `db` (`x1.xl`; empty for the
// top level): the hierarchy is followed from the top, one X line a name.
std::vector<Scope> scopes_of(const Database& db, string_view path) {
    std::vector<Scope> scopes{Scope{}};
    std::uint32_t node = 0;
    while (!path.empty()) {
        const string_view name = path.substr(0, path.find('.'));
        path.remove_prefix(name.size() == path.size() ? name.size() : name.size() + 1);
        const HierNode& at = db.hier.nodes[node];
        const Def& def = db.def(at.def);
        std::uint32_t next = kNoNode;
        for (std::uint32_t e = at.edges.start; e < at.edges.end && next == kNoNode; ++e) {
            const HierEdge& edge = db.hier.edges[e];
            if (!spice::equals_ignore_case(db.name(def.elements[edge.elem].name), name)) continue;
            Scope scope;
            scope.def = db.hier.nodes[edge.target].def;
            scope.x = {at.def, edge.elem};
            const string& parent = scopes.back().path;
            scope.path = parent.empty() ? string(name) : parent + "." + string(name);
            scopes.push_back(scope);
            next = edge.target;
        }
        CHECK(next != kNoNode);
        if (next == kNoNode) break;
        node = next;
    }
    return scopes;
}

// The answer for the parameter `name` in the scope of the instance `path`
Resolved resolved(const Database& db, string_view path, string_view name) {
    Resolver resolver(db, scopes_of(db, path));
    Sym sym = kNoSym;
    CHECK(db.names.find(name, sym));
    const Val value = resolver.resolve(resolver.last_level(), sym);
    Frame frame;
    if (value.node != kNoValueNode) frame.deps.push_back(value.node);
    return resolver.answer(string(name), value.value, nullptr, frame);
}

// The value of the parameter `name` in the scope of the instance `path`
// (it must have one)
double value_of(const Database& db, string_view path, string_view name) {
    const Resolved answer = resolved(db, path, name);
    CHECK(answer.has_value);
    return answer.value;
}

// The text of the parameter `name` of the element `element` of the
// definition of the last scope of `scopes`
string element_text(const Database& db, const std::vector<Scope>& scopes, string_view element,
                    string_view name) {
    const Def& def = db.def(scopes.back().def);
    for (const Element& e : def.elements) {
        if (!spice::equals_ignore_case(db.name(e.name), element)) continue;
        for (const ParamDef& param : def.params_of(e)) {
            if (param.has_text && db.name(param.name) == name) return span_text(db, param.text);
        }
    }
    CHECK(false);
    return {};
}

// The value of the word `word` of an element line at the last level of
// `resolver`
Outcome word_value(Resolver& resolver, string_view word) {
    resolver.open_frame();
    const Outcome value = resolver.eval_word(word, resolver.last_level());
    resolver.close_frame();
    return value;
}

bool contains(string_view text, string_view part) { return text.find(part) != string_view::npos; }

// ------------------------------------------------------------------ texts

void test_numbers_of_caveats_are_short() {
    CHECK(short_number(2) == "2");
    CHECK(short_number(1500) == "1500");
    CHECK(short_number(0.0015) == "0.0015");
    CHECK(short_number(1.4e-12) == "1.4e-12");
    CHECK(short_number(1e-6) == "1e-6");
    CHECK(short_number(-0.5) == "-0.5");
    CHECK(short_number(1.0 / 3.0) == "0.3333333");
    CHECK(short_number(1e7) == "1e7");
    CHECK(short_number(0) == "0");
}

void test_long_numbers_of_a_message_are_shortened() {
    const string big = "1" + string(308, '0');
    CHECK(short_numbers(big + " * " + big + " is not a finite number") ==
          "1e308 * 1e308 is not a finite number");
    CHECK(short_numbers("log(-1.5) of 123456789012") == "log(-1.5) of 123456789012");
}

void test_reasons_cut_long_texts() {
    CHECK(cut_for_reason("a+b") == "a+b");
    CHECK(cut_for_reason(string(120, 'a')) == string(120, 'a'));
    CHECK(cut_for_reason(string(121, 'a')) == string(120, 'a') + "…");
    // A character of several bytes counts once and is not cut.
    string wide;
    for (int i = 0; i < 121; ++i) wide += "µ";
    CHECK(cut_for_reason(wide) == wide.substr(0, 240) + "…");
}

void test_limit_texts_name_the_limits() {
    CHECK(contains(reasons::kTooDeep, "more than " + to_string(kMaxDepth) + " levels"));
    CHECK(contains(reasons::kTooMuch, "more than " + to_string(kMaxEvals) + " evaluations"));
    CHECK(contains(reasons::kTooLarge, "more than " + to_string(kMaxSticky) + " `X` lines"));
}

// ------------------------------------------------------------------ names

// The deck of the golden cases `parhier_*`, with the option line `option`
string whowins(const string& option) {
    return "* t\n" + option +
           ".subckt parvspar a b whowins=1.0\n.param whowins=5.0\nr1 a b whowins\n.ends\n"
           ".param whowins=4.0\nv1 1 0 1.0\nx1 1 0 parvspar whowins=3.0\n.end\n";
}

void test_global_takes_the_top_level_and_local_the_instance() {
    // Golden `parhier_global`, `parhier_default`: 4; `parhier_local`: 3.
    const Database global = load_text("global", whowins(".option parhier=global\n"));
    const Database plain = load_text("plain", whowins(""));
    const Database local = load_text("local", whowins(".option parhier=local\n"));
    CHECK(value_of(global, "x1", "whowins") == 4);
    CHECK(value_of(plain, "x1", "whowins") == 4);
    CHECK(value_of(local, "x1", "whowins") == 3);
    CHECK(value_of(local, "", "whowins") == 4);

    const Resolved top = resolved(global, "x1", "whowins");
    CHECK(top.chain.size() == 1 && top.chain[0].kind == StepKind::GlobalParam);
    CHECK(top.chain[0].scope.empty() && top.chain[0].has_loc && top.chain[0].loc.line == 7);
    const Resolved line = resolved(local, "x1", "whowins");
    CHECK(line.chain.size() == 1 && line.chain[0].kind == StepKind::InstanceOverride);
    CHECK(line.chain[0].scope == "x1" && line.chain[0].loc.line == 9);
}

void test_last_definition_of_a_scope_wins() {
    // Golden `dup_param`: a=2, c=3, d=7 (defined after its use), xd.b=6.
    const Database db =
        load_text("dup", "* t\n.param a=1\n.param a=2\n.param c=1 c=3\n.param d=8\nrd 1 0 d\n"
                         ".subckt sd x y\n.param b=5\n.param b=6\nrb x y b\n.ends\n"
                         "xd 1 0 sd\nv1 1 0 1\n.param d=7\n.end\n");
    CHECK(value_of(db, "", "a") == 2);
    CHECK(value_of(db, "", "c") == 3);
    CHECK(value_of(db, "", "d") == 7);
    CHECK(value_of(db, "xd", "b") == 6);
    const Resolved b = resolved(db, "xd", "b");
    CHECK(b.chain.size() == 1 && b.chain[0].kind == StepKind::LocalParam);
    CHECK(b.chain[0].loc.line == 9);
}

void test_override_reads_its_own_name_one_level_up() {
    // Golden `ovr_self_local`: 4*3, not the default 2*3 of the instance.
    const string body = ".subckt cc a b w=2\nr1 a b w\n.ends\nx1 1 0 cc w='w*3'\nv1 1 0 1\n.end\n";
    const Database local =
        load_text("self_local", "* t\n.option parhier=local\n.param w=4\n" + body);
    CHECK(value_of(local, "x1", "w") == 12);
    const Resolved w = resolved(local, "x1", "w");
    CHECK(w.chain.size() == 2 && w.chain[0].kind == StepKind::InstanceOverride);
    CHECK(w.chain[1].kind == StepKind::GlobalParam && w.chain[1].value == 4);

    // Golden `ovr_self_global`: with no `w` above the instance, HSPICE
    // rejects the deck.
    const Database alone = load_text("self_alone", "* t\n" + body);
    const Resolved none = resolved(alone, "x1", "w");
    CHECK(!none.has_value);
    CHECK(none.unresolved == reasons::override_self("w"));
}

void test_names_of_a_text_are_read_where_the_text_is_evaluated() {
    // Golden `pe_scope_local`: the default `p='w*2'` of the definition
    // reads the `w` of the instance.
    const Database db = load_text("pe_scope", "* t\n.option parhier=local\n.param w=10\n"
                                              ".subckt cc a b w=2 p='w*2'\nr1 a b p\n.ends\n"
                                              "x1 1 0 cc w=5\nv1 1 0 1\n.end\n");
    CHECK(value_of(db, "x1", "p") == 10);
    const Resolved p = resolved(db, "x1", "p");
    CHECK(p.chain.size() == 2 && p.chain[0].kind == StepKind::SubcktDefault);
    CHECK(p.chain[0].text == "w*2" && p.chain[1].kind == StepKind::InstanceOverride);
}

void test_functions_and_names_with_no_value() {
    const Database db = load_text("funcs", "* t\n.param f(x)='x*k' k=3 p='f(2)+1'\n"
                                           ".param q='nothing+1' a='b' b='a'\n"
                                           ".param g(x)='g(x)' h='g(1)' s='agauss(1,2,3)'\n"
                                           "v1 1 0 1\n.end\n");
    const Resolved p = resolved(db, "", "p");
    CHECK(p.has_value && p.value == 7);
    CHECK(p.chain.size() == 3 && p.chain[1].kind == StepKind::ParamFunction);
    CHECK(p.chain[1].name == "f");
    CHECK(p.chain[2].name == "k" && p.chain[2].value == 3);

    CHECK(resolved(db, "", "q").unresolved == reasons::undefined(db, "nothing"));
    CHECK(resolved(db, "", "a").unresolved == reasons::cycle({"a", "b", "a"}));
    CHECK(resolved(db, "", "h").unresolved == reasons::calls_itself("g"));

    // A statistical function gives its nominal value, with a caveat.
    const Resolved s = resolved(db, "", "s");
    CHECK(s.has_value && s.value == 1);
    CHECK(s.caveats.size() == 1 && s.caveats[0] == reasons::statistical_nominal("agauss"));
}

void test_words_of_an_element_line() {
    const Database db = load_text("words", "* t\n.param w=2\n.subckt cc a b\n"
                                           "r1 a b 'w*1k' tc1=agauss(0,1,3)\n.ends\n"
                                           "x1 1 0 cc\nv1 1 0 1\n.end\n");
    const std::vector<Scope> scopes = scopes_of(db, "x1");
    Resolver resolver(db, scopes);
    const Outcome r = word_value(resolver, element_text(db, scopes, "r1", "r"));
    CHECK(r.ok && r.number == 2000);
    CHECK(word_value(resolver, "1.5k").number == 1500);
    // HSPICE rejects a statistical function written in an element line
    // (golden `stat_direct`).
    const Outcome tc1 = word_value(resolver, "agauss(0,1,3)");
    CHECK(!tc1.ok && tc1.fail.why == reasons::statistical_direct("agauss"));
}

void test_temperature() {
    // Golden `temper`: 150 with `.temp 50`; `temper_default`: 125.
    const string rest = ".param pt='100+temper'\nv1 1 0 1\nr2 1 0 pt\n.end\n";
    const Database hot = load_text("temp", "* t\n.temp 50\n" + rest);
    const Database plain = load_text("temp_default", "* t\n" + rest);
    const Database nominal = load_text("temp_tnom", "* t\n.option tnom=30\n" + rest);
    CHECK(value_of(hot, "", "pt") == 150);
    CHECK(value_of(plain, "", "pt") == 125);
    CHECK(value_of(nominal, "", "pt") == 130);
    const Resolved pt = resolved(plain, "", "pt");
    CHECK(pt.chain.size() == 2 && pt.chain[1].kind == StepKind::Builtin && !pt.chain[1].has_loc);
}

// ----------------------------------------------------------------- limits

// `count` parameters `p0=1`, `p<i>='p<i-1>+1'`
string chain(int count) {
    string text = "* t\n.param p0=1\n";
    for (int i = 1; i < count; ++i) {
        text += ".param p" + to_string(i) + "='p" + to_string(i - 1) + "+1'\n";
    }
    return text + "v1 1 0 1\n.end\n";
}

void test_too_deep_chain_stops_and_is_not_kept() {
    const Database db = load_text("deep", chain(600));
    Resolver resolver(db, scopes_of(db, ""));
    Sym last = kNoSym;
    Sym near = kNoSym;
    CHECK(db.names.find("p599", last) && db.names.find("p200", near));

    const Val deep = resolver.resolve(0, last);
    CHECK(!deep.value.ok && deep.value.fail.kind == Fail::Kind::Limit);
    CHECK(deep.value.fail.why == reasons::kTooDeep);
    CHECK(deep.taint.limit);
    // The value that the limit stopped is not kept: asked from nearer,
    // the same names have their values.
    const Val shallow = resolver.resolve(0, near);
    CHECK(shallow.value.ok && shallow.value.number == 201);
}

// ---------------------------------------------------------- `.if` branches

void test_branches_with_connect_statements() {
    // Decks `connect_if_false`, `connect2_if_false_used` of
    // `scripts/hspice_kit/connect`: the branch that is not taken.
    const string rest = ".connect a b\n.else\n.connect a c\n.endif\nv1 a 0 2\nr1 a 0 1k\n"
                        "r2 b c 1k\nr3 c 0 1k\n.end\n";
    const Database off = load_text("if_false", "* t\n.param p=0\n.if (p>0)\n" + rest);
    CHECK(off.if_taken == (std::vector<Taken>{Taken::No, Taken::Yes}));
    const Database on = load_text("if_true", "* t\n.param p=1\n.if (p>0)\n" + rest);
    CHECK(on.if_taken == (std::vector<Taken>{Taken::Yes, Taken::No}));
    // A condition with no value leaves every branch unknown.
    const Database unknown = load_text("if_unknown", "* t\n.if (nothing>0)\n" + rest);
    CHECK(unknown.if_taken == (std::vector<Taken>{Taken::Unknown, Taken::Unknown}));
    CHECK(branches_taken(off) == off.if_taken);

    const Database none = load_text("if_none", "* t\nv1 a 0 2\nr1 a 0 1k\n.end\n");
    CHECK(none.if_taken.empty());
}

// ------------------------------------------------------------------- work

// The sum of `terms`, as a balanced tree of `+` (so that the expression
// stays shallow)
string sum(const std::vector<string>& terms, std::size_t from, std::size_t to) {
    if (from == to) return "0";
    if (to - from == 1) return terms[from];
    const std::size_t middle = from + (to - from) / 2;
    return "(" + sum(terms, from, middle) + "+" + sum(terms, middle, to) + ")";
}
string sum(const std::vector<string>& terms) { return sum(terms, 0, terms.size()); }

// A deck of the tests of the work, with the path of the element `r1` to
// evaluate and its value
struct Shape {
    string text;
    string path;
    double want = 0;
};

// `n` top-level functions; each is called once in one element, or, with
// `same`, the first one `n` times with different arguments.
Shape funcs(int n, bool same) {
    Shape shape{"* t\nv1 1 0 1\n", "", 0};
    std::vector<string> calls;
    for (int i = 0; i < n; ++i) {
        shape.text += ".param f" + to_string(i) + "(x)='x*2'\n";
        calls.push_back(same ? "f0(" + to_string(i) + ")" : "f" + to_string(i) + "(1)");
        shape.want += same ? 2.0 * i : 2.0;
    }
    shape.text += "r1 1 0 '" + sum(calls) + "'\n.end\n";
    return shape;
}

// Under LOCAL, a top-level `f`, `n` unused subckts that define `f`, and
// `cf` (which defines `f`) holding `leaf`, whose element calls `f(1)` `n`
// times, or, with `body`, reads `n` body `.param` lines that each call `f`.
Shape nearest(int n, bool body) {
    Shape shape{"* t\n.option parhier=local\n.param f(x)='x*2'\nv1 1 0 1\n", "x1.xl", 0};
    for (int i = 0; i < n; ++i) {
        shape.text += ".subckt u" + to_string(i) + " a b\n.param f(x)='x*5'\n.ends\n";
    }
    shape.text += ".subckt leaf a b\n";
    std::vector<string> terms;
    for (int i = 0; i < n; ++i) {
        if (body) shape.text += ".param p" + to_string(i) + "='f(" + to_string(i) + ")'\n";
        terms.push_back(body ? "p" + to_string(i) : "f(1)");
        shape.want += body ? 3.0 * i : 3.0;
    }
    shape.text += "r1 a b '" + sum(terms) + "'\n.ends\n.subckt cf a b\n.param f(x)='x*3'\n"
                  "xl a b leaf\n.ends\nx1 1 0 cf\n.end\n";
    return shape;
}

// The work of the evaluation of the value of `r1` of `shape`
std::uint64_t work_of(const string& name, const Shape& shape) {
    const Database db = load_text(name, shape.text);
    const std::vector<Scope> scopes = scopes_of(db, shape.path);
    const string text = element_text(db, scopes, "r1", "r");
    Resolver resolver(db, scopes);
    const Outcome value = word_value(resolver, text);
    CHECK(value.ok && value.number == shape.want);
    return resolver.work();
}

// One evaluation costs work linear in the number of `.param` functions,
// calls and definitions: doubling the deck at most about doubles the
// work, where a scan of all functions at each call, or a copy of the list
// of the subckts that define a function at each call, would make it 4
// times as much.
void test_work_is_linear() {
    struct Case {
        const char* name;
        Shape (*shape)(int);
    };
    const Case cases[] = {
        {"funcs", [](int n) { return funcs(n, false); }},
        {"funcs_same", [](int n) { return funcs(n, true); }},
        {"adv", [](int n) { return nearest(n, false); }},
        {"advmem", [](int n) { return nearest(n, true); }},
    };
    for (const Case& c : cases) {
        const std::uint64_t small = work_of(string(c.name) + "_1000", c.shape(1000));
        const std::uint64_t large = work_of(string(c.name) + "_2000", c.shape(2000));
        CHECK(small > 0 && static_cast<double>(large) / static_cast<double>(small) < 2.5);
    }
}

} // namespace

int main() {
    test_numbers_of_caveats_are_short();
    test_long_numbers_of_a_message_are_shortened();
    test_reasons_cut_long_texts();
    test_limit_texts_name_the_limits();
    test_global_takes_the_top_level_and_local_the_instance();
    test_last_definition_of_a_scope_wins();
    test_override_reads_its_own_name_one_level_up();
    test_names_of_a_text_are_read_where_the_text_is_evaluated();
    test_functions_and_names_with_no_value();
    test_words_of_an_element_line();
    test_temperature();
    test_too_deep_chain_stops_and_is_not_kept();
    test_branches_with_connect_statements();
    test_work_is_linear();
    return test_result("params tests");
}
