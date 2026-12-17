// The resolution of parameters on small decks: which definition of a name
// wins, the texts of the reasons, the limits of one call, the `.if`
// conditions, and the work of a call. The golden cases named are measured on HSPICE.
#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/old/load.h"
#include "query/old/params/budget.h"
#include "query/old/params/cond.h"
#include "query/old/params/format.h"
#include "query/old/params/reasons.h"
#include "query/old/params/resolver.h"
#include "query/old/show.h"
#include "temp_folder.h"
#include "text/chars.h"

using namespace spice::query;
using namespace spice::query::old;
using spice::Sym;
using std::string;
using std::string_view;
using std::to_string;

namespace {

Database load_text(const string& text) {
    TempFolder folder;
    LoadOptions options;
    options.path = folder.write("main.sp", text).string();
    Database db;
    LoadError error;
    EXPECT_TRUE(load(options, db, error));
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
        EXPECT_NE(next, kNoNode);
        if (next == kNoNode) break;
        node = next;
    }
    return scopes;
}

// The answer for the parameter `name` in the scope of the instance `path`
Resolved resolved(const Database& db, string_view path, string_view name) {
    Resolver resolver(db, scopes_of(db, path));
    Sym sym = kNoSym;
    EXPECT_TRUE(db.names.find(name, sym));
    const Val value = resolver.resolve(resolver.last_level(), sym);
    Frame frame;
    if (value.node != kNoValueNode) frame.deps.push_back(value.node);
    return resolver.answer(string(name), value.value, nullptr, frame);
}

// The value of the parameter `name` in the scope of the instance `path`
// (it must have one)
double value_of(const Database& db, string_view path, string_view name) {
    const Resolved answer = resolved(db, path, name);
    EXPECT_TRUE(answer.has_value);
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
    ADD_FAILURE() << "no text of `" << name << "` on `" << element << "`";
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

// The deck of the golden cases `parhier_*`, with the option line `option`
string whowins(const string& option) {
    return "* t\n" + option +
           ".subckt parvspar a b whowins=1.0\n.param whowins=5.0\nr1 a b whowins\n.ends\n"
           ".param whowins=4.0\nv1 1 0 1.0\nx1 1 0 parvspar whowins=3.0\n.end\n";
}

// `count` parameters `p0=1`, `p<i>='p<i-1>+1'`
string chain(int count) {
    string text = "* t\n.param p0=1\n";
    for (int i = 1; i < count; ++i) {
        text += ".param p" + to_string(i) + "='p" + to_string(i - 1) + "+1'\n";
    }
    return text + "v1 1 0 1\n.end\n";
}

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
std::uint64_t work_of(const Shape& shape) {
    const Database db = load_text(shape.text);
    const std::vector<Scope> scopes = scopes_of(db, shape.path);
    const string text = element_text(db, scopes, "r1", "r");
    Resolver resolver(db, scopes);
    const Outcome value = word_value(resolver, text);
    EXPECT_TRUE(value.ok);
    EXPECT_EQ(value.number, shape.want);
    return resolver.work();
}

} // namespace

TEST(ParamTexts, NumbersOfCaveatsAreShort) {
    EXPECT_EQ(short_number(2), "2");
    EXPECT_EQ(short_number(1500), "1500");
    EXPECT_EQ(short_number(0.0015), "0.0015");
    EXPECT_EQ(short_number(1.4e-12), "1.4e-12");
    EXPECT_EQ(short_number(1e-6), "1e-6");
    EXPECT_EQ(short_number(-0.5), "-0.5");
    EXPECT_EQ(short_number(1.0 / 3.0), "0.3333333");
    EXPECT_EQ(short_number(1e7), "1e7");
    EXPECT_EQ(short_number(0), "0");
}

TEST(ParamTexts, LongNumbersOfAMessageAreShortened) {
    const string big = "1" + string(308, '0');
    EXPECT_EQ(short_numbers(big + " * " + big + " is not a finite number"),
              "1e308 * 1e308 is not a finite number");
    EXPECT_EQ(short_numbers("log(-1.5) of 123456789012"), "log(-1.5) of 123456789012");
}

TEST(ParamTexts, ReasonsCutLongTexts) {
    EXPECT_EQ(cut_for_reason("a+b"), "a+b");
    EXPECT_EQ(cut_for_reason(string(120, 'a')), string(120, 'a'));
    EXPECT_EQ(cut_for_reason(string(121, 'a')), string(120, 'a') + "…");
    // A character of several bytes counts once and is not cut.
    string wide;
    for (int i = 0; i < 121; ++i) wide += "µ";
    EXPECT_EQ(cut_for_reason(wide), wide.substr(0, 240) + "…");
}

TEST(ParamTexts, LimitTextsNameTheLimits) {
    EXPECT_TRUE(contains(reasons::kTooDeep, "more than " + to_string(kMaxDepth) + " levels"));
    EXPECT_TRUE(
        contains(reasons::kTooMuch, "more than " + to_string(kMaxEvals) + " evaluations"));
    EXPECT_TRUE(
        contains(reasons::kTooLarge, "more than " + to_string(kMaxSticky) + " `X` lines"));
}

TEST(Resolver, GlobalTakesTheTopLevelAndLocalTheInstance) {
    // Golden `parhier_global`, `parhier_default`: 4; `parhier_local`: 3.
    const Database global = load_text(whowins(".option parhier=global\n"));
    const Database plain = load_text(whowins(""));
    const Database local = load_text(whowins(".option parhier=local\n"));
    EXPECT_EQ(value_of(global, "x1", "whowins"), 4);
    EXPECT_EQ(value_of(plain, "x1", "whowins"), 4);
    EXPECT_EQ(value_of(local, "x1", "whowins"), 3);
    EXPECT_EQ(value_of(local, "", "whowins"), 4);

    const Resolved top = resolved(global, "x1", "whowins");
    ASSERT_EQ(top.chain.size(), 1u);
    EXPECT_EQ(top.chain[0].kind, StepKind::GlobalParam);
    EXPECT_TRUE(top.chain[0].scope.empty());
    EXPECT_TRUE(top.chain[0].has_loc);
    EXPECT_EQ(top.chain[0].loc.line, 7u);
    const Resolved line = resolved(local, "x1", "whowins");
    ASSERT_EQ(line.chain.size(), 1u);
    EXPECT_EQ(line.chain[0].kind, StepKind::InstanceOverride);
    EXPECT_EQ(line.chain[0].scope, "x1");
    EXPECT_EQ(line.chain[0].loc.line, 9u);
}

TEST(Resolver, LastDefinitionOfAScopeWins) {
    // Golden `dup_param`: a=2, c=3, d=7 (defined after its use), xd.b=6.
    const Database db =
        load_text("* t\n.param a=1\n.param a=2\n.param c=1 c=3\n.param d=8\nrd 1 0 d\n"
                  ".subckt sd x y\n.param b=5\n.param b=6\nrb x y b\n.ends\n"
                  "xd 1 0 sd\nv1 1 0 1\n.param d=7\n.end\n");
    EXPECT_EQ(value_of(db, "", "a"), 2);
    EXPECT_EQ(value_of(db, "", "c"), 3);
    EXPECT_EQ(value_of(db, "", "d"), 7);
    EXPECT_EQ(value_of(db, "xd", "b"), 6);
    const Resolved b = resolved(db, "xd", "b");
    ASSERT_EQ(b.chain.size(), 1u);
    EXPECT_EQ(b.chain[0].kind, StepKind::LocalParam);
    EXPECT_EQ(b.chain[0].loc.line, 9u);
}

TEST(Resolver, OverrideReadsItsOwnNameOneLevelUp) {
    // Golden `ovr_self_local`: 4*3, not the default 2*3 of the instance.
    const string body = ".subckt cc a b w=2\nr1 a b w\n.ends\nx1 1 0 cc w='w*3'\nv1 1 0 1\n.end\n";
    const Database local = load_text("* t\n.option parhier=local\n.param w=4\n" + body);
    EXPECT_EQ(value_of(local, "x1", "w"), 12);
    const Resolved w = resolved(local, "x1", "w");
    ASSERT_EQ(w.chain.size(), 2u);
    EXPECT_EQ(w.chain[0].kind, StepKind::InstanceOverride);
    EXPECT_EQ(w.chain[1].kind, StepKind::GlobalParam);
    EXPECT_EQ(w.chain[1].value, 4);

    // Golden `ovr_self_global`: with no `w` above the instance, HSPICE
    // rejects the deck.
    const Database alone = load_text("* t\n" + body);
    const Resolved none = resolved(alone, "x1", "w");
    EXPECT_FALSE(none.has_value);
    EXPECT_EQ(none.unresolved, reasons::override_self("w"));
}

TEST(Resolver, NamesOfATextAreReadWhereTheTextIsEvaluated) {
    // Golden `pe_scope_local`: the default `p='w*2'` of the definition
    // reads the `w` of the instance.
    const Database db = load_text("* t\n.option parhier=local\n.param w=10\n"
                                  ".subckt cc a b w=2 p='w*2'\nr1 a b p\n.ends\n"
                                  "x1 1 0 cc w=5\nv1 1 0 1\n.end\n");
    EXPECT_EQ(value_of(db, "x1", "p"), 10);
    const Resolved p = resolved(db, "x1", "p");
    ASSERT_EQ(p.chain.size(), 2u);
    EXPECT_EQ(p.chain[0].kind, StepKind::SubcktDefault);
    EXPECT_EQ(p.chain[0].text, "w*2");
    EXPECT_EQ(p.chain[1].kind, StepKind::InstanceOverride);
}

TEST(Resolver, FunctionsAndNamesWithNoValue) {
    const Database db = load_text("* t\n.param f(x)='x*k' k=3 p='f(2)+1'\n"
                                  ".param q='nothing+1' a='b' b='a'\n"
                                  ".param g(x)='g(x)' h='g(1)' s='agauss(1,2,3)'\n"
                                  "v1 1 0 1\n.end\n");
    const Resolved p = resolved(db, "", "p");
    EXPECT_TRUE(p.has_value);
    EXPECT_EQ(p.value, 7);
    ASSERT_EQ(p.chain.size(), 3u);
    EXPECT_EQ(p.chain[1].kind, StepKind::ParamFunction);
    EXPECT_EQ(p.chain[1].name, "f");
    EXPECT_EQ(p.chain[2].name, "k");
    EXPECT_EQ(p.chain[2].value, 3);

    EXPECT_EQ(resolved(db, "", "q").unresolved, reasons::undefined(db, "nothing"));
    EXPECT_EQ(resolved(db, "", "a").unresolved, reasons::cycle({"a", "b", "a"}));
    EXPECT_EQ(resolved(db, "", "h").unresolved, reasons::calls_itself("g"));

    // A statistical function gives its nominal value, with a caveat.
    const Resolved s = resolved(db, "", "s");
    EXPECT_TRUE(s.has_value);
    EXPECT_EQ(s.value, 1);
    ASSERT_EQ(s.caveats.size(), 1u);
    EXPECT_EQ(s.caveats[0], reasons::statistical_nominal("agauss"));
}

TEST(Resolver, WordsOfAnElementLine) {
    const Database db = load_text("* t\n.param w=2\n.subckt cc a b\n"
                                  "r1 a b 'w*1k' tc1=agauss(0,1,3)\n.ends\n"
                                  "x1 1 0 cc\nv1 1 0 1\n.end\n");
    const std::vector<Scope> scopes = scopes_of(db, "x1");
    Resolver resolver(db, scopes);
    const Outcome r = word_value(resolver, element_text(db, scopes, "r1", "r"));
    EXPECT_TRUE(r.ok);
    EXPECT_EQ(r.number, 2000);
    EXPECT_EQ(word_value(resolver, "1.5k").number, 1500);
    // HSPICE rejects a statistical function written in an element line
    // (golden `stat_direct`).
    const Outcome tc1 = word_value(resolver, "agauss(0,1,3)");
    EXPECT_FALSE(tc1.ok);
    EXPECT_EQ(tc1.fail.why, reasons::statistical_direct("agauss"));
}

TEST(Resolver, Temperature) {
    // Golden `temper`: 150 with `.temp 50`; `temper_default`: 125.
    const string rest = ".param pt='100+temper'\nv1 1 0 1\nr2 1 0 pt\n.end\n";
    const Database hot = load_text("* t\n.temp 50\n" + rest);
    const Database plain = load_text("* t\n" + rest);
    const Database nominal = load_text("* t\n.option tnom=30\n" + rest);
    EXPECT_EQ(value_of(hot, "", "pt"), 150);
    EXPECT_EQ(value_of(plain, "", "pt"), 125);
    EXPECT_EQ(value_of(nominal, "", "pt"), 130);
    const Resolved pt = resolved(plain, "", "pt");
    ASSERT_EQ(pt.chain.size(), 2u);
    EXPECT_EQ(pt.chain[1].kind, StepKind::Builtin);
    EXPECT_FALSE(pt.chain[1].has_loc);
}

TEST(Resolver, TooDeepChainStopsAndIsNotKept) {
    const Database db = load_text(chain(600));
    Resolver resolver(db, scopes_of(db, ""));
    Sym last = kNoSym;
    Sym near = kNoSym;
    ASSERT_TRUE(db.names.find("p599", last));
    ASSERT_TRUE(db.names.find("p200", near));

    const Val deep = resolver.resolve(0, last);
    EXPECT_FALSE(deep.value.ok);
    EXPECT_EQ(deep.value.fail.kind, Fail::Kind::Limit);
    EXPECT_EQ(deep.value.fail.why, reasons::kTooDeep);
    EXPECT_TRUE(deep.taint.limit);
    // The value that the limit stopped is not kept: asked from nearer,
    // the same names have their values.
    const Val shallow = resolver.resolve(0, near);
    EXPECT_TRUE(shallow.value.ok);
    EXPECT_EQ(shallow.value.number, 201);
}

TEST(IfBranches, WithConnectStatements) {
    // Decks `connect_if_false`, `connect2_if_false_used` of
    // `scripts/hspice_kit/connect`: the branch that is not taken.
    const string rest = ".connect a b\n.else\n.connect a c\n.endif\nv1 a 0 2\nr1 a 0 1k\n"
                        "r2 b c 1k\nr3 c 0 1k\n.end\n";
    const Database off = load_text("* t\n.param p=0\n.if (p>0)\n" + rest);
    EXPECT_EQ(off.if_taken, (std::vector<Taken>{Taken::No, Taken::Yes}));
    const Database on = load_text("* t\n.param p=1\n.if (p>0)\n" + rest);
    EXPECT_EQ(on.if_taken, (std::vector<Taken>{Taken::Yes, Taken::No}));
    // A condition with no value leaves every branch unknown.
    const Database unknown = load_text("* t\n.if (nothing>0)\n" + rest);
    EXPECT_EQ(unknown.if_taken, (std::vector<Taken>{Taken::Unknown, Taken::Unknown}));
    EXPECT_EQ(branches_taken(off), off.if_taken);

    const Database none = load_text("* t\nv1 a 0 2\nr1 a 0 1k\n.end\n");
    EXPECT_TRUE(none.if_taken.empty());
}

// The work of one evaluation is linear in the number of `.param` functions,
// calls and definitions: doubling the deck about doubles it. A scan of all
// functions, or a copy of the subckts that define one, at each call would
// make it 4 times as much.
TEST(Resolver, WorkIsLinear) {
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
        SCOPED_TRACE(c.name);
        const std::uint64_t small = work_of(c.shape(1000));
        const std::uint64_t large = work_of(c.shape(2000));
        EXPECT_GT(small, 0u);
        EXPECT_LT(static_cast<double>(large) / static_cast<double>(small), 2.5);
    }
}
