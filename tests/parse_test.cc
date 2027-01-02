// What the parse tree keeps of a value: its text, its quotes and the faults
// that HSPICE rejects in it; the arguments of a source function; the values
// of a `.temp` line.
#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <vector>

#include "parse/value_faults.h"
#include "spice/parser.h"
#include "temp_folder.h"
#include "text/chars.h"

using namespace spice;

namespace {

using Fault = Value::Fault;

// The parse of the netlist `text` (a title line is added)
struct Parsed {
    Deck deck;

    const SourceFile& file() const { return *deck.files[deck.top_files[0]]; }
    const Scope& root() const { return file().root; }
    std::string_view text(Span span) const { return text_of(file().text, span); }
};

Parsed parse(const std::string& text) {
    TempFolder folder;
    Parsed parsed;
    parsed.deck = parse_deck({folder.write("deck.sp", "* test\n" + text).string()});
    return parsed;
}

} // namespace

TEST(ParsedValue, NumberKeepsItsText) {
    Parsed p = parse("R1 a b 1k\nR2 a b r=2.5e-6\n.param w=3u\n");
    const Value& r1 = p.root().resistors[0].word;
    ASSERT_TRUE(r1.is_number());
    EXPECT_EQ(r1.as_number(), 1000.0);
    EXPECT_EQ(p.text(r1.text()), "1k");
    EXPECT_FALSE(r1.quoted());
    EXPECT_EQ(p.text(p.root().resistors[1].key.text()), "2.5e-6");
    EXPECT_EQ(p.text(p.root().params[0].value.text()), "3u");
}

TEST(ParsedValue, ExpressionKeepsWhetherItIsQuoted) {
    Parsed p = parse(".param a='2*w' b=\"3*w\" c=w*4\n.option x=\"str\"\n");
    const std::vector<KeyValue>& params = p.root().params;
    ASSERT_EQ(params.size(), 3u);
    EXPECT_EQ(p.text(params[0].value.text()), "2*w");
    EXPECT_TRUE(params[0].value.quoted());
    EXPECT_EQ(p.text(params[1].value.text()), "3*w");
    EXPECT_TRUE(params[1].value.quoted());
    EXPECT_EQ(p.text(params[2].value.text()), "w*4");
    EXPECT_FALSE(params[2].value.quoted());
    EXPECT_TRUE(p.root().options[0].value.quoted());
}

TEST(ParsedValue, FunctionBodyIsAValue) {
    Parsed p = parse(".param f(x)='x*2' g(y)=y+1\n");
    const std::vector<ParamFunction>& functions = p.root().param_functions;
    ASSERT_EQ(functions.size(), 2u);
    EXPECT_EQ(p.text(functions[0].body.text()), "x*2");
    EXPECT_TRUE(functions[0].body.quoted());
    EXPECT_EQ(p.text(functions[1].body.text()), "y+1");
    EXPECT_FALSE(functions[1].body.quoted());
}

// The body of a function is read as the value of a parameter is
TEST(ParsedValue, FunctionBodyWithoutQuotes) {
    for (const std::string body :
         {"2k", "a", "(a + 1k)*2", "max(a, 3k)", "max(a,\n+ 3k)", "a>1?2:3", "(a>1)?2:3", "!a",
          "agauss(a,0,'2*1')", "opt1('a*2' a 'a*3')", "\"a*2\"", "'a*2'"}) {
        Parsed p = parse(".param x=" + body + " y=1\n.param f(a)=" + body + " z=1\n");
        EXPECT_TRUE(p.root().diagnostics.empty()) << body;
        ASSERT_EQ(p.root().params.size(), 3u) << body;
        ASSERT_EQ(p.root().param_functions.size(), 1u) << body;
        const Value& value = p.root().params[0].value;
        const Value& same = p.root().param_functions[0].body;
        EXPECT_EQ(p.text(same.text()), p.text(value.text()));
        EXPECT_EQ(same.quoted(), value.quoted()) << body;
    }
}

// After the `=`, a group in parentheses holds spaces and goes on on `+` lines,
// also both (deck `paren_plus_call`; docs/HSPICE.md, "Comments, quotes and
// continuation lines")
TEST(ParsedValue, GroupWithSpacesAndLines) {
    for (const std::string value :
         {"max(1k, 3k)", "max(1k,\n+ 3k)", "max(1k, 2k,\n+ 3k)", "max( 1k, $ c\n+ 3k )*2",
          "agauss(1k, 0,\n+ '3')", "OPT1('1k', 0,\n+ '3')", "(1k + 2k\n\n+ + 3k)"}) {
        for (const std::string line :
             {".param w=", ".param f(x)=", ".option w=", ".model m nmos w=", ".subckt s a b w=",
              "X1 a b s w=", "M1 d g s b n w=", "R1 a b r=", "V1 a b dc="}) {
            Parsed p = parse(line + value + "\nR9 a b 1\n");
            EXPECT_TRUE(p.root().diagnostics.empty()) << line << value;
        }
        Parsed p = parse("X1 a b s w=" + value + " m=2\n");
        ASSERT_EQ(p.root().subckt_calls.size(), 1u) << value;
        ASSERT_EQ(p.root().subckt_calls[0].params.size(), 2u) << value;
        EXPECT_EQ(p.text(p.root().subckt_calls[0].params[0].value.text()), value);
    }
    // a space ends the word of a value line, also in a group
    EXPECT_EQ(parse("R1 a b max(1k, 3k)\n").root().diagnostics.size(), 1u);
}

TEST(ParsedValue, NumberOfAWordKeepsTheWord) {
    // HSPICE reads `2<3` on an element line as 2 (`ut3_r_number`)
    Parsed p = parse("M1 d g 0 0 nch w=2<3\n");
    const Value& w = p.root().mosfets[0].params[0].value;
    ASSERT_TRUE(w.is_number());
    EXPECT_EQ(w.as_number(), 2.0);
    EXPECT_EQ(p.text(w.text()), "2<3");
}

// The `)` of a list can stand on a line of its own, after comments
TEST(ClosingParenthesis, OnItsOwnLine) {
    for (const std::string before :
         {"\n", " $ oxide\n", "$ oxide\n", "\n* oxide\n", " $ a\n\n$ b\n"}) {
        const std::string close = before + "+ )\n";
        for (const std::string line : {".model nch nmos ( level=54\n+ tox=2n", "X1 a b s ( w=1 l=2",
                                       "M1 d g s b n ( w=1u l=2u", "E1 a b PWL(1) c d (0,0 1,1"}) {
            Parsed p = parse(line + close + "R1 a b 1\n");
            EXPECT_TRUE(p.root().diagnostics.empty()) << line << close;
            EXPECT_EQ(p.root().resistors.size(), 1u) << line << close;
        }
    }
}

TEST(SourceFunction, ArgumentsInParentheses) {
    Parsed p = parse("V1 a 0 PULSE(0 1.8, 0 '2*t'\n+ 1n)\n");
    const Source& v = p.root().voltage_sources[0];
    EXPECT_EQ(p.text(v.func_name), "PULSE");
    EXPECT_EQ(p.text(v.func_text()), "0 1.8, 0 '2*t'\n+ 1n");
    ASSERT_EQ(v.func_args.size(), 5u);
    EXPECT_EQ(p.text(v.func_args[1].written()), "1.8");
    EXPECT_EQ(v.func_args[1].as_number(), 1.8);
    EXPECT_EQ(p.text(v.func_args[3].written()), "'2*t'");
    EXPECT_TRUE(v.func_args[3].quoted());
    EXPECT_EQ(p.text(v.func_args[3].text()), "2*t");
    EXPECT_EQ(v.func_args[4].as_number(), 1e-9);
}

// The `)` can stand on a line of its own, after comments and empty lines
TEST(SourceFunction, LinesWithNoArgument) {
    for (const std::string end : {")", " )", "\n+ )", "\n+)", " $ last\n+ )", "\n* c\n+ )",
                                  "\n+\n\n+ )", " ,\n+ )", " * c )\n+ )"}) {
        Parsed p = parse("V1 a 0 PWL(\n+ 0 0.5 $ first\n+ 1n 1" + end + " ac=1\n");
        // (an odd number of PWL values gives a warning)
        EXPECT_TRUE(p.root().diagnostics.empty()) << end;
        ASSERT_EQ(p.root().voltage_sources.size(), 1u) << end;
        const Source& v = p.root().voltage_sources[0];
        EXPECT_EQ(v.func_args.size(), 4u) << end;
        EXPECT_EQ(v.func_values, 4u) << end;
        EXPECT_EQ(p.text(v.func_text()), "0 0.5 $ first\n+ 1n 1") << end;
        EXPECT_EQ(p.text(v.ac_mag.text()), "1") << end;
    }
    for (const std::string none : {"()", "( )", "(\n+ )", "( $ c\n+\n+ )"}) {
        Parsed p = parse("V1 a 0 PWL" + none + "\n");
        ASSERT_EQ(p.root().voltage_sources.size(), 1u) << none;
        const Source& v = p.root().voltage_sources[0];
        EXPECT_TRUE(v.func_args.empty()) << none;
        EXPECT_EQ(p.text(v.func_text()), "") << none;
        EXPECT_EQ(v.func_text().line, v.func_name.line) << none;
    }
    // A `*` after a space starts a comment (deck `unquoted_space`), which hides
    // the `)`: an error, and the line has no function
    Parsed p = parse("V1 a 0 SIN(0 1 *2)\n");
    ASSERT_EQ(p.root().voltage_sources.size(), 1u);
    EXPECT_FALSE(p.root().voltage_sources[0].func_name.is_set());
    EXPECT_TRUE(p.root().order[0].has_error);
}

TEST(SourceFunction, ArgumentsWithoutParentheses) {
    Parsed p = parse("I1 a 0 SIN 0 1 1meg ac=1\n");
    const Source& i = p.root().current_sources[0];
    EXPECT_EQ(p.text(i.func_text()), "0 1 1meg");
    ASSERT_EQ(i.func_args.size(), 3u);
    EXPECT_EQ(i.func_args[2].as_number(), 1e6);
    EXPECT_EQ(p.text(i.ac_mag.text()), "1");
}

TEST(SourceFunction, WordThatIsNoValueHasItsText) {
    Parsed p = parse("V1 a 0 PWL(0 0 1n 1 R td=1n)\n");
    const Source& v = p.root().voltage_sources[0];
    ASSERT_EQ(v.func_args.size(), 6u);
    EXPECT_EQ(p.text(v.func_args[4].written()), "R");
    EXPECT_FALSE(v.func_args[4].is_set());
    EXPECT_EQ(p.text(v.func_args[5].written()), "td=1n");
    EXPECT_FALSE(v.func_args[5].is_set());
}

// The repeat of a PWL is `R=1n` or `R 1n`, and a bare `R` is `R=0`: in its
// parentheses, after them, and twice (decks `pwl_repeat_*` of
// tests/hspice)
TEST(SourceFunction, TheRepeatOfAPwl) {
    const auto repeats = [](const std::string& function) {
        Parsed p = parse(".param q=1n\nV1 a 0 " + function + "\n");
        EXPECT_TRUE(p.root().diagnostics.empty()) << function;
        const Source& v = p.root().voltage_sources.at(0);
        EXPECT_EQ(v.func_values, 6u) << function;
        std::string out;
        for (const auto* params : {&v.func_params, &v.params}) {
            for (const KeyValue& kv : *params) {
                out.append(p.text(kv.key)).append("=").append(p.text(kv.value.written())) += " ";
            }
        }
        return out;
    };
    EXPECT_EQ(repeats("pwl(0 0 1n 1 2n 0) r"), "r=r ");
    EXPECT_EQ(repeats("pwl(0 0 1n 1 2n 0) r r"), "r=r r=r ");
    EXPECT_EQ(repeats("pwl(0 0 1n 1 2n 0) r 1n"), "r=1n ");
    EXPECT_EQ(repeats("pwl(0 0 1n 1 2n 0) r q ac 1"), "r=q ");
    EXPECT_EQ(repeats("pwl(0 0 1n 1 2n 0) r 1n r"), "r=1n r=r ");
    EXPECT_EQ(repeats("pwl(0 0 1n 1 2n 0) r td=1n"), "r=r td=1n ");
    EXPECT_EQ(repeats("pwl 0 0 1n 1 2n 0 r 1n"), "r=1n ");
    EXPECT_EQ(repeats("pwl(0 0 1n 1 2n 0 r)"), "r=r ");
    EXPECT_EQ(repeats("pwl(0 0 1n 1 2n 0, r, 1n)"), "r=1n ");
    EXPECT_EQ(repeats("pwl(0 0 1n 1 2n 0 r 1n td=1n) r"), "r=1n td=1n r=r ");
}

// Decks `rf_*`, `p_rf`: `hb`, `hbac` and `snac` are lists of numbers
TEST(SourceFunction, RfWords) {
    const auto shown = [](const std::string& line) {
        Parsed p = parse(line + "\n");
        if (!p.root().diagnostics.empty()) return std::string("error");
        const Source& s = p.root().order[0].kind == RecordKind::Port ? p.root().port_elements[0]
                                                                     : p.root().voltage_sources[0];
        std::string out = "dc " + std::string(p.text(s.dc.text())) + " ac " +
                          std::string(p.text(s.ac_mag.text())) + " " +
                          std::string(p.text(s.func_name));
        for (const KeyValue& kv : s.params) {
            out.append(" ").append(p.text(kv.key)).append("=").append(p.text(kv.value.text()));
        }
        return out;
    };
    EXPECT_EQ(shown("v1 a 0 1 hb 1 0 hb k 'k*2' ac 1 90"), "dc 1 ac 1  hb=1 hb=0 hb=k hb=k*2");
    EXPECT_EQ(shown("v1 a 0 ac 1 hbac=1,90 snac 1"), "dc  ac 1  hbac=1 hbac=90 snac=1");
    EXPECT_EQ(shown("v1 a 0 hb 1,0 pulse(0 1) m=2"), "dc  ac  pulse hb=1 hb=0 m=2");
    EXPECT_EQ(shown("v1 a 0 hb"), "dc hb ac  "); // a parameter
    EXPECT_EQ(shown("v1 a 0 hb ac 1"), "dc hb ac 1 ");
    EXPECT_EQ(shown("p1 a 0 hbac 1 port=1"), "dc  ac   hbac=1 port=1");
    EXPECT_EQ(shown("v1 a 0 1 hb"), "error");
}

TEST(SourceFunction, PwlFileHasNoArguments) {
    Parsed p = parse("V1 a 0 PWL pwlfile='w.txt'\n");
    const Source& v = p.root().voltage_sources[0];
    EXPECT_TRUE(v.func_args.empty());
    EXPECT_EQ(p.text(v.func_text()), "");
}

TEST(ValueFault, OfAText) {
    EXPECT_EQ(value_fault("2*w", true), Fault::None);
    EXPECT_EQ(value_fault("a $ b", true), Fault::DollarInQuotes);
    // outside quotes a `$` starts a comment
    EXPECT_EQ(value_fault("max(1k, $ c\n+ 3k)", false), Fault::None);
    EXPECT_EQ(value_fault("agauss(0,0,'1 $ 2')", false), Fault::DollarInQuotes);
    EXPECT_EQ(value_fault("a\n* c\n+ b", true), Fault::LineInQuotes);
    EXPECT_EQ(value_fault("a\n\n+ b", true), Fault::LineInQuotes);
    EXPECT_EQ(value_fault("a\n   \n+ b", true), Fault::LineInQuotes);
    EXPECT_EQ(value_fault("a\n$ c\n+ b", true), Fault::LineInQuotes);
    EXPECT_EQ(value_fault("a\n+\n+ b", true), Fault::None);
    EXPECT_EQ(value_fault("max(1k,\n* c\n+ 3k)", false), Fault::CommentInParens);
    EXPECT_EQ(value_fault("max(1k,\n\n+ 3k)", false), Fault::None);
    // a comment line outside quotes and parentheses is passed over
    EXPECT_EQ(value_fault("a+\n* (note {x} $\n+ b", false), Fault::None);
    EXPECT_EQ(value_fault("{a}", true), Fault::Braces);
    // the first line that HSPICE does not join comes first
    EXPECT_EQ(value_fault("{a} $\n* c\n+ b", true), Fault::LineInQuotes);
}

// The fault stays on the value, for each reader of it, and the parser gives one
// error for the statement: queries, editor and circuit have the same one.
TEST(ValueFault, IsOnTheValueWithOneErrorForItsStatement) {
    Parsed p = parse(".param a='1 $ 2' b='3\n* note\n+ *4' c=max(1k,\n* note\n+ 3k)\n"
                     ".param f(x)='x $ 2'\n"
                     "V1 n 0 PWL(0 '0.3 $ c' 1n 1)\n"
                     "R1 n 0 r='1k'\n"
                     ".option sim=\"{x}\"\n"
                     "R2 n 0 max(1k,\n* note\n+ 3k)\n");
    const Scope& root = p.root();
    ASSERT_EQ(root.params.size(), 3u);
    EXPECT_EQ(root.params[0].value.fault(), Fault::DollarInQuotes);
    EXPECT_EQ(root.params[1].value.fault(), Fault::LineInQuotes);
    EXPECT_EQ(root.params[2].value.fault(), Fault::CommentInParens);
    EXPECT_EQ(root.param_functions[0].body.fault(), Fault::DollarInQuotes);
    EXPECT_EQ(root.voltage_sources[0].func_args.at(1).fault(), Fault::DollarInQuotes);
    EXPECT_EQ(root.resistors[0].key.fault(), Fault::None);
    EXPECT_EQ(root.options[0].value.fault(), Fault::Braces);

    std::vector<std::pair<DiagnosticKind, std::string_view>> found;
    for (const Diagnostic& d : root.diagnostics) {
        EXPECT_EQ(d.severity(), Severity::Error);
        found.emplace_back(d.kind, p.text(d.at));
    }
    using Kind = DiagnosticKind;
    EXPECT_EQ(found, (std::vector<std::pair<Kind, std::string_view>>{
                         {Kind::DollarInQuotes, "'1 $ 2'"},
                         {Kind::DollarInQuotes, "'x $ 2'"},
                         {Kind::DollarInQuotes, "'0.3 $ c'"},
                         {Kind::Braces, "\"{x}\""},
                         {Kind::CommentInParens, "max(1k,\n* note\n+ 3k)"}}));
}

// `{...}` is one value with a fault (decks `param_braces`, `param_braces_param`,
// `brace_quoted_param`: HSPICE rejects it). The rest of its line reads.
TEST(ValueFault, BracesAreOneValue) {
    struct Case {
        const char* line;
        std::vector<std::string_view> values;
    };
    for (const Case& test : std::vector<Case>{
             {".param a={vdd*2} d=3", {"{vdd*2}"}},
             {".param a = { vdd * 2 } d=3", {"{ vdd * 2 }"}},
             {".param a={b}*2 d=3", {"{b}*2"}},
             {".param a=2*{b}+{c d} e=3", {"2*{b}+{c d}"}},
             {".param a={max({b}, 2)} d=3", {"{max({b}, 2)}"}},
             {".param a=max({b c}, 2) d=3", {"max({b c}, 2)"}},
             {".param a={b +\n+ c} d=3", {"{b +\n+ c}"}},
             {".param a='{b}*2' d=3", {"{b}*2"}},
             {".param a='b}' d=3", {"b}"}},
             {".param f(x)={x * 2}", {"{x * 2}"}},
             {"R1 a b {r}", {"{r}"}},
             {"R1 a b r={r} w={2 * w}", {"{r}", "{2 * w}"}},
             {"C1 a b '{c}' ic=0", {"{c}"}},
             {"L1 a b {l} ic=0", {"{l}"}},
             {"V1 a 0 dc {vdd} ac {m} {p}", {"{vdd}", "{m}", "{p}"}},
             {"V1 a 0 pulse(0 {v + 1} '{t}' 1n)", {"{v + 1}", "{t}"}},
             {"V1 a 0 sin 0 {v} {f}", {"{v}", "{f}"}},
             {"I1 a 0 {i}", {"{i}"}},
             {"M1 d g s b nch w={w} l='{l}'", {"{w}", "{l}"}},
             {"M1 d g s b nch {w} {l}", {"{w}", "{l}"}},
             {"Q1 c b e qmod {area}", {"{area}"}},
             {"D1 a k dmod {area}", {"{area}"}},
             {"E1 a 0 b c {gain}", {"{gain}"}},
             {"E1 a 0 vol='{gain}*v(b)'", {"{gain}*v(b)"}},
             {"G1 a 0 cur={v(b) / 1k}", {"{v(b) / 1k}"}},
             {"F1 a 0 v1 {gain}", {"{gain}"}},
             {"K1 L1 L2 {k}", {"{k}"}},
             {"X1 a b inv w={w} l = { l * 2 }", {"{w}", "{ l * 2 }"}},
             {"B1 a 0 file={v(b) * 2}", {"{v(b) * 2}"}},
             {".model nch nmos level=1 vto={vt} tox=1n", {"{vt}"}},
             {".option scale={s} post=1", {"{s}"}},
             {".ic v(a)={vdd} v(b)=1", {"{vdd}"}},
             {".nodeset v(a)={vdd}", {"{vdd}"}},
             {".tran 1n {t}", {"{t}"}},
             {".dc v1 0 '{vdd}' 0.1", {"{vdd}"}},
             {".temp {t}", {"{t}"}},
         }) {
        SCOPED_TRACE(test.line);
        Parsed p = parse(std::string(test.line) + "\n");
        const Scope& root = p.root();
        std::vector<std::string_view> values;
        for (Record record : root.order) {
            EXPECT_FALSE(record.has_error);
            for_each_value(root, record, [&](const Value& value) {
                if (value.fault() == Fault::Braces) values.push_back(p.text(value.text()));
            });
        }
        EXPECT_EQ(values, test.values);
        ASSERT_EQ(root.diagnostics.size(), 1u);
        EXPECT_EQ(root.diagnostics[0].kind, DiagnosticKind::Braces);
        EXPECT_EQ(root.diagnostics[0].severity(), Severity::Error);
    }
}

// The numbers of a Q or D line can be expressions in quotes, as those of an M
// line
TEST(ParsedValue, NumbersInQuotesAfterAModelName) {
    Parsed p = parse("D1 a k dio 2 '2*a' m=2\nQ1 c b e npn 'a' off\nD2 a k dio 'a' 1 'b'\n");
    const Scope& root = p.root();
    ASSERT_EQ(root.diodes.size(), 2u);
    ASSERT_EQ(root.diodes[0].positional.size(), 2u);
    EXPECT_EQ(root.diodes[0].positional[0].as_number(), 2);
    EXPECT_EQ(p.text(root.diodes[0].positional[1].text()), "2*a");
    EXPECT_EQ(root.diodes[0].params.size(), 1u);
    ASSERT_EQ(root.bjts[0].positional.size(), 1u);
    EXPECT_EQ(p.text(root.bjts[0].positional[0].text()), "a");
    ASSERT_EQ(root.diagnostics.size(), 1u);
    EXPECT_EQ(root.diagnostics[0].kind, DiagnosticKind::TooManyValues);
    EXPECT_EQ(root.diagnostics[0].pos.line, 4u);
}

// A `.subckt` line with braces in a default keeps its definition
TEST(ValueFault, BracesInADefault) {
    Parsed p = parse(".subckt inv a b w={wn*2} l=1u\nR1 a b {w}\n.ends\n");
    ASSERT_EQ(p.root().subckts.size(), 1u);
    const Subckt& inv = p.root().subckts[0];
    ASSERT_EQ(inv.params.size(), 2u);
    EXPECT_EQ(inv.params[0].value.fault(), Fault::Braces);
    EXPECT_EQ(p.text(inv.params[1].key), "l");
    EXPECT_EQ(inv.body.resistors.size(), 1u);
    EXPECT_EQ(p.root().diagnostics.size(), 1u);
    EXPECT_EQ(inv.body.diagnostics.size(), 1u);
}

// HSPICE rejects an analysis or a measure with braces (decks `brace_meas`, `brace_temp`), and
// ignores an output with them (`brace_print`, `brace_probe`, `brace_probe_quoted`), but not of a
// `.plot` or in the quotes of an expression (decks `out_braces_plot`, `out_braces_par`)
TEST(ValueFault, BracesInAnalysisAndOutputLines) {
    for (const auto& [line, kind] : std::vector<std::pair<std::string, DiagnosticKind>>{
             {".meas tran d trig v(a) val={vdd/2} rise=1 targ v(b) val=1 fall=1",
              DiagnosticKind::Braces},
             {".meas tran m max v({a})", DiagnosticKind::Braces},
             {".meas tran m find v(a) when v(b)={x}", DiagnosticKind::Braces},
             {".print tran v(a) {v(b)*2}", DiagnosticKind::BracesOutput},
             {".print v({a})", DiagnosticKind::BracesOutput},
             {".probe v('{a}')", DiagnosticKind::BracesOutput},
             {".plot tran v(a) v({b})", DiagnosticKind::Braces},
             {".print tran v(a) par('{v(b)*2}')", DiagnosticKind::Braces},
             {".noise v({a}) v1", DiagnosticKind::Braces},
             // (HSPICE stops at the `precision=12`: `out_start_x3`)
             {".print dc precision=12 v(a) {v(b)*2}", DiagnosticKind::Syntax},
         }) {
        SCOPED_TRACE(line);
        Parsed p = parse(line + "\n");
        ASSERT_EQ(p.root().diagnostics.size(), 1u);
        EXPECT_EQ(p.root().diagnostics[0].kind, kind);
        EXPECT_EQ(p.root().diagnostics[0].is_warning(), kind == DiagnosticKind::BracesOutput);
    }
    // (braces in a comment are no braces)
    EXPECT_TRUE(parse(".tran 1n 2n $ {t}\n* {x}\n+ 3n\n").root().diagnostics.empty());
}

// A `{` with no `}` on its logical line is not a value
TEST(ValueFault, ABraceThatDoesNotClose) {
    for (const std::string line : {"R1 a b {r", "R1 a b {r\n* c\nR2 a b 1k", ".param a={b"}) {
        SCOPED_TRACE(line);
        Parsed p = parse(line + "\n");
        ASSERT_EQ(p.root().diagnostics.size(), 1u);
        EXPECT_EQ(p.root().diagnostics[0].severity(), Severity::SyntaxError);
    }
}

// The forms that the parser keeps and HSPICE rejects or warns about
// (parse/kept_forms.h): each gives one diagnostic, at its statement.
TEST(KeptForms, AFunctionWithNoArguments) {
    // Deck `func_zero_args`
    Parsed p = parse(".param f0()='2' f1(x)='x'\n");
    ASSERT_EQ(p.root().diagnostics.size(), 1u);
    const Diagnostic& d = p.root().diagnostics[0];
    EXPECT_EQ(d.kind, DiagnosticKind::FuncNoArgs);
    EXPECT_EQ(d.severity(), Severity::Error);
    EXPECT_EQ(p.text(d.at), "f0");
    EXPECT_EQ(d.pos.line, 2u);
}

// Decks `reserved_*` of tests/hspice: `temper` and `time` name no parameter
TEST(KeptForms, AParameterWithAReservedName) {
    for (const std::string line :
         {".param temper=5", ".param a=1 TIME=2", ".param temper(x)='x*2'", "x1 a s temper=5",
          ".subckt s p time=2\n.ends", ".subckt s p\n.param Temper=1\n.ends"}) {
        SCOPED_TRACE(line);
        Parsed p = parse(line + "\n");
        const bool in_body = line.find("\n.param") != std::string::npos;
        const Scope& scope = in_body ? p.root().subckts.at(0).body : p.root();
        ASSERT_EQ(scope.diagnostics.size(), 1u);
        EXPECT_STREQ(kind_name(scope.diagnostics[0].kind), "reserved_name");
        EXPECT_EQ(scope.diagnostics[0].severity(), Severity::Error);
        const std::string name = ascii_lower(p.text(scope.diagnostics[0].at));
        EXPECT_TRUE(name == "temper" || name == "time") << name;
    }
    // An argument and a parameter of a card can have the name, and `hertz` a parameter
    EXPECT_TRUE(parse(".param f(temper)='temper*2' g(time)='time' hertz=5 temp=3 times=1\n"
                      ".model rm r rsh=1 temper=5\nx1 a s hertz=1 temp=2\n")
                    .root()
                    .diagnostics.empty());
}

// Decks `data_short_row` and `data_no_rows` of tests/hspice. Rows can be on
// any lines (`dc_data_two`).
TEST(KeptForms, TheRowsOfADataBlock) {
    Parsed p = parse(".data d1 a b\n1 2 3\n4\n.enddata\n.data d2 a b\n1 2\n3\n.enddata\n"
                     ".data d3 a\n.enddata\n.data d4 a dataform\n'2*k'\n.enddata\n"
                     ".data d5 mer file='f' a=1\n.enddata\n");
    EXPECT_EQ(p.root().data.size(), 5u);
    const std::vector<Diagnostic>& diagnostics = p.root().diagnostics;
    ASSERT_EQ(diagnostics.size(), 2u);
    for (const Diagnostic& d : diagnostics) {
        EXPECT_STREQ(kind_name(d.kind), "data_rows");
        EXPECT_FALSE(d.is_warning());
    }
    EXPECT_EQ(p.text(diagnostics[0].at), "d2");
    EXPECT_NE(diagnostics[0].message.find("3 values for 2 parameters"), std::string::npos);
    EXPECT_EQ(p.text(diagnostics[1].at), "d3");
    EXPECT_NE(diagnostics[1].message.find("no rows"), std::string::npos);
}

TEST(KeptForms, PwlValues) {
    // Deck `pwl_r_param_last`: the parameter `r` is a value, the fourth
    Parsed p = parse(".param r=2\n"
                     "V1 1 0 PWL 0 0.3 1n r\n"
                     "V2 2 0 PWL 0 0.3 1n 1\n"
                     "V3 3 0 PWL(0 0.3 1n 1) R=1n\n"
                     "V4 4 0 PWL(0 0.3 1n 1 2n 0.5) R=1n\n"
                     "V5 5 0 PWL(0 0.3 1n 1) R\n"
                     "V6 6 0 PWL(0 0.3 1n 1 R=1n)\n");
    const std::vector<Diagnostic>& diagnostics = p.root().diagnostics;
    ASSERT_EQ(diagnostics.size(), 3u);
    // an odd count: the last time point has no value
    EXPECT_EQ(diagnostics[0].kind, DiagnosticKind::PwlOddValues);
    EXPECT_EQ(diagnostics[0].pos.line, 3u);
    EXPECT_NE(diagnostics[0].message.find("`1n`"), std::string::npos);
    // a repeat time at the last time point is dropped (deck
    // `pwl_repeat_key_only`); before it, or a bare `R`, is kept
    EXPECT_EQ(diagnostics[1].kind, DiagnosticKind::PwlRepeatDropped);
    EXPECT_EQ(diagnostics[1].pos.line, 5u);
    EXPECT_TRUE(diagnostics[1].is_warning());
    // (also in the parentheses: deck `pwl_repeat_in_last`)
    EXPECT_EQ(diagnostics[2].kind, DiagnosticKind::PwlRepeatDropped);
    EXPECT_EQ(diagnostics[2].pos.line, 8u);
}

// `(o 0)` and `o 0` are the same two nodes, before each form of the line
TEST(ControlledSource, ItsNodesCanStandInParentheses) {
    auto shape = [](const std::string& line) {
        Parsed p = parse(line + "\n");
        if (p.root().controlled_sources.size() != 1) return std::string("not read");
        const ControlledSource& e = p.root().controlled_sources[0];
        std::string out(p.text(e.n1));
        out.append(" ").append(p.text(e.n2)).append(" ").append(p.text(e.keyword));
        out.append(" ").append(p.text(e.function));
        for (Span input : e.inputs) out.append(" ").append(p.text(input));
        return out + " coeffs=" + std::to_string(e.coeffs.size()) +
               " params=" + std::to_string(e.params.size());
    };
    EXPECT_EQ(shape("E1 o 0 VCVS in 0 2"), "o 0 VCVS  in 0 coeffs=1 params=0");
    for (const std::string form :
         {"in 0 2", "VCVS in 0 2", "VCVS (in 0) 2", "POLY(1) in 0 0 1", "VOL='v(in)*2'",
          "VCVS VOL='v(in)*2' max=5", "PWL(1) in 0 0,0 1,1"}) {
        EXPECT_NE(shape("E1 o 0 " + form), "not read") << form;
        EXPECT_EQ(shape("E1 (o 0) " + form), shape("E1 o 0 " + form)) << form;
        EXPECT_EQ(shape("E1 (o,0) " + form), shape("E1 o 0 " + form)) << form;
    }
    // (2^63 inputs need more nodes than the line has)
    const std::string many = "E1 o 0 POLY(9223372036854775808) 1 2\n";
    EXPECT_EQ(parse(many).root().diagnostics.size(), 1u);
    for (const std::string form : {"vs 2", "CCCS vs 2", "POLY(1) vs 0 1"}) {
        EXPECT_NE(shape("F1 o 0 " + form), "not read") << form;
        EXPECT_EQ(shape("F1 (o 0) " + form), shape("F1 o 0 " + form)) << form;
    }
}

// HSPICE rejects a port that is written twice (deck `nr_port_twice` of
// tests/hspice). The definition stays, so its lines are read.
TEST(SubcktLine, APortWrittenTwice) {
    Parsed p = parse(".subckt s p q P r q\nr1 p q 1\n.ends\n.subckt t p q\n.ends\n");
    ASSERT_EQ(p.root().diagnostics.size(), 1u);
    const Diagnostic& d = p.root().diagnostics[0];
    EXPECT_EQ(std::string(kind_name(d.kind)), "duplicate_port");
    EXPECT_EQ(d.severity(), Severity::Error);
    EXPECT_EQ(p.text(d.at), "P");
    EXPECT_NE(d.message.find("`s`"), std::string::npos) << d.message;
    ASSERT_EQ(p.root().subckts.size(), 2u);
    EXPECT_EQ(p.root().subckts[0].ports.size(), 5u);
    EXPECT_EQ(p.root().subckts[0].body.resistors.size(), 1u);
}

// HSPICE ignores a line with one word, with a warning (decks `element_alone*` and
// `word_alone_*` of tests/hspice), and stops at two words (`element_one_node`).
TEST(ElementLine, WithOneWord) {
    for (const char* line : {"r2", "x2", "m2 $ note", "run\n+ $ note", "y1", "100", "---", "@x@",
                             "rmod.x", ")", "\""}) {
        const Parsed p = parse(std::string("r1 a b 1\n") + line + "\n* note\nr3 a b 1");
        EXPECT_EQ(p.root().order.size(), 2u) << line;
        ASSERT_EQ(p.root().diagnostics.size(), 1u) << line;
        const Diagnostic& d = p.root().diagnostics[0];
        EXPECT_STREQ(kind_name(d.kind), "word_alone") << line;
        EXPECT_TRUE(d.is_warning()) << line;
        EXPECT_EQ(p.text(d.at), std::string(line).substr(0, d.at.len)) << line;
    }
    for (const char* line : {"r2 a", "r2\n+ a", "goal=1", "##", "[end]", "]", "}", "===="}) {
        const Parsed p = parse(line);
        ASSERT_EQ(p.root().diagnostics.size(), 1u) << line;
        EXPECT_FALSE(p.root().diagnostics[0].is_warning()) << line;
    }
}

// The last word before the parameters of an X line is its subckt.
TEST(SubcktCall, ALineWithNoSubckt) {
    Parsed p = parse("x1 k=1\nx2 a b cell k=1\n");
    ASSERT_EQ(p.root().subckt_calls.size(), 1u);
    EXPECT_EQ(p.text(p.root().subckt_calls[0].subckt), "cell");
    ASSERT_EQ(p.root().diagnostics.size(), 1u);
    EXPECT_EQ(p.root().diagnostics[0].kind, DiagnosticKind::NoSubcktName);
}

// Of a key that is written twice the last value counts (decks `elem_dup_kw`,
// `mos_kw_and_positional`), also for the coupling.
TEST(MutualInductor, TheLastCouplingCounts) {
    Parsed p = parse("k1 l1 l2 k=0.5 K=0.9 m=2\nk2 l1 l2 0.7\nk3 l1 l2 0.7 k=0.8\n");
    ASSERT_EQ(p.root().mutual_inductors.size(), 3u);
    const MutualInductor& k = p.root().mutual_inductors[0];
    EXPECT_EQ(k.key.as_number(), 0.9);
    ASSERT_EQ(k.params.size(), 1u);
    EXPECT_EQ(p.text(k.params[0].key), "m");
    EXPECT_EQ(p.root().mutual_inductors[1].word.as_number(), 0.7);
    EXPECT_EQ(p.root().diagnostics.size(), 1u); // `k3`: both forms on one line
    EXPECT_FALSE(p.root().order[1].has_error);
    EXPECT_TRUE(p.root().order[2].has_error);
}

// Decks `k_*`: the inductors, and the coupling or the core
TEST(MutualInductor, Forms) {
    struct Line {
        const char* text;
        std::size_t inductors;
        const char* word;
    };
    for (const Line& want : {
             Line{"k1 l1 l2 mc", 2, "mc"},
             Line{"k1 l1 l2 'c*1' mag=0", 2, "c*1"},
             Line{"k1 l1 l2 c*0.5", 2, "c*0.5"},
             Line{"k1 l1 mc mag=0", 1, "mc"},
             Line{"k1 l1 x1.l2 l3 mc", 3, "mc"},
             Line{"k1 l1 l2 ideal", 2, "ideal"},
             Line{"k1 l1 l2 k=ideal", 2, ""},
         }) {
        Parsed p = parse(std::string(want.text) + "\n");
        ASSERT_EQ(p.root().mutual_inductors.size(), 1u) << want.text;
        EXPECT_TRUE(p.root().diagnostics.empty()) << want.text;
        const MutualInductor& k = p.root().mutual_inductors[0];
        EXPECT_EQ(k.inductors.size(), want.inductors) << want.text;
        EXPECT_EQ(p.text(k.word.text()), want.word) << want.text;
        EXPECT_NE(k.word.is_set(), k.key.is_set()) << want.text;
    }
    for (const char* line : {"k1 l1 0.5", "k1 l1 l2 l3 0.5", "k1 l1 l2 l3 'mc'", "k1 l1 k=0.5",
                             "k1 l1 l2", "k1 mc", "k1 k=0.5"}) {
        // (`l2` of `k1 l1 l2` is a core)
        const std::size_t errors = std::string(line) == "k1 l1 l2" ? 0u : 1u;
        EXPECT_EQ(parse(std::string(line) + "\n").root().diagnostics.size(), errors) << line;
    }
}

// Decks `l_reluctance*`, `l_nt_*`: more inductors on one line
TEST(Inductor, MoreThanOne) {
    struct Line {
        const char* text;
        std::size_t nodes, params;
    };
    for (const Line& want : {
             Line{"L1 (a 0) (b 0) reluctance=(1,1,'k*1e9' 2 2 1e9) shortall=no", 4, 7},
             Line{"L1 a 0 reluctance=(1,1,1e9)", 2, 3},
             Line{"L1 a 0 b 0 reluctance file='l.dat' shortall=no", 4, 2},
             Line{"L1 a 0 b 0 c 0 transformer_nt=1,2,k", 6, 3},
         }) {
        Parsed p = parse(std::string(want.text) + "\n");
        ASSERT_EQ(p.root().multiports.size(), 1u) << want.text;
        EXPECT_TRUE(p.root().diagnostics.empty()) << want.text;
        EXPECT_EQ(p.root().multiports[0].nodes.size(), want.nodes) << want.text;
        EXPECT_EQ(p.root().multiports[0].params.size(), want.params) << want.text;
    }
    for (const char* line : {
             "L1 a 0 b reluctance=(1,1,1e9)",
             "L1 a 0 b 0 reluctance=(1,1,1e9,2,2)",
             "L1 a 0 b 0 reluctance=(1,3,1e9)",
             "L1 a 0 b 0 reluctance",
             "L1 a 0 b 0 transformer_nt=(1,2,3)",
             "L1 a 0 b 0 transformer_nt=(1)",
             "L1 a 0 1n transformer_nt=(1)",
         }) {
        EXPECT_EQ(parse(std::string(line) + "\n").root().diagnostics.size(), 1u) << line;
    }
}

// The time is linear in the number of words, and the stack does not grow with it
TEST(Source, ManyWordsOfHarmonicBalance) {
    for (const char* word : {"hb ", "hb, ", "hbac=snac ", "r "}) {
        std::string line = "v1 a 0 pwl 0 0 ";
        for (int k = 0; k < 100000; ++k) line += word;
        Parsed p = parse(line + "1\nr1 a 0 1k\n");
        EXPECT_EQ(p.root().resistors.size(), 1u) << word;
    }
}

TEST(Multiport, ANumberOfLinesThatNoIntegerHolds) {
    Parsed p = parse("w1 a 0 b 0 n=1e300 l=1 rlgcmodel=x\n");
    ASSERT_EQ(p.root().diagnostics.size(), 1u);
    EXPECT_NE(p.root().diagnostics[0].message.find(" 2e300 "), std::string::npos)
        << p.root().diagnostics[0].message;
}

// Decks `e_*`, `f_delay`, `g_forms`: the form of a line, its numbers and the place of the
// first one after the `/`
TEST(ControlledSource, Forms) {
    using Form = ControlledSource::Form;
    struct Line {
        const char* text;
        Form form;
        std::size_t inputs, numbers, denominator, params;
    };
    for (const Line& want : {
             Line{"E1 o 0 a 0 max=5 min=-5 2.0", Form::Linear, 2, 1, 0, 2},
             Line{"E1 o 0 a 0 1 2 3 m=2", Form::Poly, 2, 3, 0, 1},
             Line{"E1 o 0 poly(2) a 0 b 0 3", Form::Poly, 4, 1, 0, 0},
             Line{"G1 o 0 vcr ppwl(1) a 0 delta=1m (0,1k) (1,2k)", Form::Pwl, 2, 4, 0, 1},
             Line{"F1 o 0 and(2) v1,v2 0 0 1 1", Form::Pwl, 2, 4, 0, 0},
             Line{"E1 o 0 laplace (a,0) 1,2u / 1,'k*2',3p scale=2", Form::Laplace, 2, 5, 2, 1},
             Line{"G1 o 0 pole a 0 1 1k,0 / 1 2k,0", Form::Pole, 2, 6, 3, 0},
             Line{"E1 o 0 ztrans a 0 1 0.5 / 1 0.2 maxf=1meg", Form::Ztrans, 2, 4, 2, 1},
             Line{"G1 o 0 freq a 0 1k,0,0 10k,-3,-45 delf=1k", Form::Freq, 2, 6, 0, 1},
             Line{"G1 o 0 foster a 0 1m 0 (1k,0)/(-1meg,0) (2k,1k)/(-1meg,2meg)", Form::Foster, 2,
                  10, 0, 0},
             Line{"H1 o 0 delay v1 td=1n scale=2", Form::Delay, 1, 0, 0, 2},
             Line{"E1 o 0 opamp a b 1k", Form::Opamp, 2, 1, 0, 0},
             Line{"E1 o 0 a b level=1", Form::Opamp, 2, 0, 0, 1},
             Line{"E1 o 0 a b level=2 3", Form::Transformer, 2, 1, 0, 1},
             Line{"E1 o 0 transformer a b 3", Form::Transformer, 2, 1, 0, 0},
             Line{"E1 o 0 noise data=nd", Form::Noise, 0, 0, 0, 1},
             Line{"E1 o 0 vmrf a 0 b 0 freq=1g phase=0", Form::Vmrf, 4, 0, 0, 2},
             Line{"F1 o 0 vmrf v1 v2 freq=1g", Form::Vmrf, 2, 0, 0, 1},
             Line{"E1 o 0 noise 0 2", Form::Linear, 2, 1, 0, 0}, // a node with this name
             Line{"G1 o 0 noise='1e-20'", Form::Behavioral, 0, 0, 0, 1},
         }) {
        Parsed p = parse(std::string(want.text) + "\n");
        ASSERT_EQ(p.root().controlled_sources.size(), 1u) << want.text;
        EXPECT_TRUE(p.root().diagnostics.empty()) << want.text;
        const ControlledSource& e = p.root().controlled_sources[0];
        EXPECT_EQ(e.form, want.form) << want.text;
        EXPECT_EQ(e.inputs.size(), want.inputs) << want.text;
        EXPECT_EQ(e.coeffs.size(), want.numbers) << want.text;
        EXPECT_EQ(e.denominator, want.denominator) << want.text;
        EXPECT_EQ(e.params.size(), want.params) << want.text;
    }
    for (const char* line : {
             "E1 o 0 a 0",
             "E1 o 0 a 0 max=1",
             "G1 o 0 a 0 level=1",
             "E1 o 0 poly(1) a 0",
             "E1 o 0 poly a 0 0 2",
             "E1 o 0 pwl(1) a 0 0,0 1",
             "E1 o 0 pwl(1) a 0 0,0 m=1 1,1",
             "E1 o 0 laplace a 0 1 2u",
             "E1 o 0 laplace a 0 1,2u/1,1u",
             "E1 o 0 transformer a 0",
             "E1 o 0 freq a 0 1k,0,0",
             "E1 o 0 opamp a",
             "E1 o 0 level=0 a 0 2",
             "G1 o 0 vcr epwl(1) a 0 0,1k 1,2k",
             "H1 o 0 laplace v1 1 / 1 1u",
         }) {
        Parsed p = parse(std::string(line) + "\n");
        EXPECT_EQ(p.root().diagnostics.size(), 1u) << line;
        ASSERT_EQ(p.root().order.size(), 1u) << line; // (its output nodes are read)
        EXPECT_TRUE(p.root().order[0].has_error) << line;
    }
}

namespace {

// The names of the R lines of the top level, then the number of diagnostics
std::string resistors_and_faults(const std::string& text) {
    Parsed p = parse(text);
    std::string out;
    for (const Passive& r : p.root().resistors) out.append(p.text(r.name)).append(" ");
    return out + std::to_string(p.root().diagnostics.size());
}

} // namespace

// ------------------------------------------------------------------- names

// The nodes of `X1 <nodes> sub`, joined by a space, and the number of faults
std::string nodes_and_faults(const std::string& nodes) {
    Parsed p = parse("X1 " + nodes + " sub\n");
    std::string found;
    for (const SubcktCall& call : p.root().subckt_calls) {
        for (Span node : call.nodes) found.append(p.text(node)).append(" ");
    }
    return found + std::to_string(p.root().diagnostics.size());
}

// The characters that HSPICE allows in the name of a node (table 3 of IBIS-ISS
// 1.0, which Synopsys wrote as a part of HSPICE, and the backslash of names
// that come from Verilog)
TEST(ParsedName, HasEachCharacterThatHspiceAllows) {
    for (const char c : std::string("~!@#%^&_<>?/|\\")) {
        const std::string first = c + std::string("ab");
        EXPECT_EQ(nodes_and_faults(first + " c"), first + " c 0");
        EXPECT_EQ(nodes_and_faults(std::string(1, c) + " c"), std::string(1, c) + " c 0");
    }
    for (const char c : std::string("~!@#$%^&*-_+<>?/[]|\\:;")) {
        const std::string inside = std::string("a") + c + "b";
        EXPECT_EQ(nodes_and_faults(inside + " c"), inside + " c 0");
    }
}

// Names that a tool wrote from Verilog or from a layout: a `$` after a `\` is
// a character, not the start of a comment
TEST(ParsedName, WithABackslash) {
    for (const std::string name :
         {R"(\$93)", R"(\$1__t1)", R"(\AES_Comp/Krg_94)", R"(u.gen\[6\].b.out)", R"(a\)"}) {
        EXPECT_EQ(nodes_and_faults("in " + name + " out"), "in " + name + " out 0");
        Parsed p = parse("C1 " + name + " 0 7f\n");
        ASSERT_EQ(p.root().capacitors.size(), 1u) << name;
        EXPECT_EQ(p.text(p.root().capacitors[0].n1), name);
    }
    Parsed p = parse(R"(R_1\$1 a \$2 1k $ note)"
                     "\n");
    ASSERT_EQ(p.root().resistors.size(), 1u);
    EXPECT_EQ(p.text(p.root().resistors[0].name), R"(R_1\$1)");
    EXPECT_TRUE(p.root().diagnostics.empty());
}

// A word that starts with `;` is no name
TEST(ParsedName, DoesNotStartWithASemicolon) {
    EXPECT_EQ(nodes_and_faults("a ;b"), "1");
    EXPECT_EQ(parse("C1 a b 1p ; note\n").root().diagnostics.size(), 1u);
}

// A block whose first line fails (here: no name) is skipped whole, so its
// lines do not join the level around it
TEST(FailedBlock, IsSkippedWhole) {
    for (const std::string first : {".subckt", ".sub", ".SU", ".macro", ".mac"}) {
        for (const std::string last : {".ends", ".EOM"}) {
            EXPECT_EQ(resistors_and_faults(first + "\nR1 a b 1\n" + last + "\nR2 a b 2\n"), "R2 1")
                << first << " " << last;
        }
    }
    for (const std::string first : {".data", ".da"}) {
        for (const std::string last : {".enddata", ".endd"}) {
            EXPECT_EQ(resistors_and_faults(first + "\nR1 a b 1\n" + last + "\nR2 a b 2\n"), "R2 1")
                << first << " " << last;
        }
    }
}

// A comma before the name of an `.ends` line is a space, also where a block is skipped. (The fault
// is in the body of `out`.)
TEST(FailedBlock, EndsAtTheNameOfItsEnds) {
    for (const std::string ends : {".ends out", ".ends,out"}) {
        const std::string text =
            ".subckt out a\n.subckt in a w=1 c\nR1 a 0 1\n" + ends + "\nR2 a 0 2\nX1 a out\n";
        EXPECT_EQ(resistors_and_faults(text), "R2 0") << ends;
    }
}

// A `.data` block ends before any other block, and before the end of the block around it. (The
// fault of this one is in the body.)
TEST(FailedBlock, OfDataEndsInItsLevel) {
    EXPECT_EQ(resistors_and_faults(".subckt s a\n.data\n.ends\nR1 a b 1\n.enddata\nR2 a b 2\n"),
              "R1 R2 0");
    Parsed p = parse(".data d a\n.subckt s a\n.ends\n.enddata\n");
    EXPECT_EQ(p.root().subckts.size(), 1u);
}

// Text after an `.endl` is an error, but the section is closed: its lines
// are read neither by the parser nor by the skip of a later block
TEST(FailedBlock, SectionWithTextAfterItsEndl) {
    const std::string section = ".lib tt\nR9 a b 9\n.end\n.endl tt x\n";
    EXPECT_EQ(resistors_and_faults(section + "R1 a b 1\n"), "R1 1");
    EXPECT_EQ(resistors_and_faults(section + ".subckt\nR1 a b 1\n.ends\nR2 a b 2\n"), "R2 2");
}

// HSPICE stops at a quote with text after it and no end, but in a `.title` (decks
// `unknown_command_quote*` and `quote_open_*` of tests/hspice)
TEST(KeptCommand, WithAQuoteThatHasNoEnd) {
    for (const char* line : {".foo x='1", ".foo x=\"1", ".foo it's", ".width out='80",
                             ".save 'v(a)", ".probe dc v(a) 'x", ".probe dc par('v(a)*2)",
                             ".meas dc x find v(a) at='1", ".meas dc x param='a*2\n+ + 1"}) {
        SCOPED_TRACE(line);
        Parsed p = parse(std::string(line) + "\nr1 a 0 1\n");
        const std::vector<Diagnostic>& found = p.root().diagnostics;
        ASSERT_FALSE(found.empty());
        EXPECT_EQ(found.back().kind, DiagnosticKind::Syntax);
        const char quote = p.file().text[found.back().at.start];
        EXPECT_TRUE(quote == '\'' || quote == '"') << quote;
        EXPECT_EQ(p.root().resistors.size(), 1u);
    }
    for (const char* line :
         {".title it's", ".print dc v(a) '", ".foo x='1\n+ 2'", ".foo x=1 $ it's",
          ".probe dc par('v(a)*2') \"v(b)\"", ".meas dc x find 'v(a)' at=1"}) {
        SCOPED_TRACE(line);
        Parsed p = parse(line);
        EXPECT_EQ(p.root().order.size(), 1u);
        for (const Diagnostic& d : p.root().diagnostics) {
            EXPECT_EQ(d.kind, DiagnosticKind::Unknown);
        }
    }
}

// HSPICE stops at braces too, but in a `.title`, and in a command that it does not know (decks
// `kept_fft_braces`, `title_braces`, `unknown_command_braces` and `func_command_braces` of
// tests/hspice)
TEST(KeptCommand, WithBraces) {
    const auto kinds = [](const char* line) {
        Parsed p = parse(line);
        EXPECT_EQ(p.root().commands.size(), 1u);
        std::vector<DiagnosticKind> found;
        for (const Diagnostic& d : p.root().diagnostics) found.push_back(d.kind);
        return found;
    };
    using Kinds = std::vector<DiagnosticKind>;
    for (const char* line : {".fft {v(a)}", ".width out={80}", ".pz {v(b)} v1", ".save {v(a)}"}) {
        EXPECT_EQ(kinds(line), Kinds{DiagnosticKind::Braces}) << line;
    }
    for (const char* line : {".foo x={1}", ".func f(x) {x*2}"}) {
        EXPECT_EQ(kinds(line), Kinds{DiagnosticKind::Unknown}) << line;
    }
    EXPECT_EQ(kinds(".title {a b}"), Kinds());
}

// HSPICE uses what is in a plain `.prot` region, and only leaves it out of its listing (decks
// `prot_*` of tests/hspice).
TEST(Protected, APlainRegionIsRead) {
    Parsed p = parse(".prot\nr1 a 0 1\n.prot $ note\n.param w=2\n.unprot\n.unprotect\n"
                     ".protect\nr2 a 0 w\n.end\n.unprot\nr3 a 0 1\n");
    EXPECT_EQ(p.root().resistors.size(), 2u);
    EXPECT_EQ(p.root().params.size(), 1u);
    EXPECT_TRUE(p.root().encrypted_blocks.empty());
    EXPECT_TRUE(p.root().diagnostics.empty());
}

// Such text changes the statements around the line: HSPICE adds it to the one before
// (`prot_plus`, `unprot_words`), or leaves out the elements of the region (`prot_words`).
TEST(Protected, TextAfterTheCommand) {
    for (const char* line : {".prot words", ".prot\n+ 2", ".unprot words", ".unprot\n+ m=2"}) {
        SCOPED_TRACE(line);
        Parsed p = parse(std::string("v1 a 0\n") + line + "\nr1 a 0 1\n");
        EXPECT_EQ(p.root().resistors.size(), 1u);
        ASSERT_EQ(p.root().diagnostics.size(), 1u);
        EXPECT_EQ(p.root().diagnostics[0].kind, DiagnosticKind::TrailingText);
    }
}

TEST(Protected, AnEncryptedBlockIsSkipped) {
    Parsed p = parse("r1 a 0 1\n.prot freelib\nx&%\n.end\n.unprot\nr2 a 0 1\n");
    EXPECT_EQ(p.root().resistors.size(), 2u);
    ASSERT_EQ(p.root().encrypted_blocks.size(), 1u);
    EXPECT_EQ(p.root().encrypted_blocks[0].first_line, 3u); // (after a title line)
    EXPECT_EQ(p.root().encrypted_blocks[0].last_line, 5u);
    ASSERT_EQ(p.root().diagnostics.size(), 1u);
    EXPECT_EQ(p.root().diagnostics[0].kind, DiagnosticKind::Encrypted);
}

// As `metaencrypt` leaves the devices of a kit: the lines of each body are encrypted, with the
// `.unprot` line below them. What is around them can be read.
TEST(Protected, AnEncryptedBlockWithNoEnd) {
    Parsed p = parse(".subckt nch d g s b w=1u l=30n\n.prot freelib\n)Q x;\nm1 a\\\n.ends nch\n"
                     ".subckt pch d g s b w=1u l=30n\n.PROT Custom\n)Q x;\n.ends pch\n"
                     "m1 a b 0 0 nmos\n.prot freelib\nx1 y z\n");
    ASSERT_EQ(p.root().subckts.size(), 2u);
    for (const Subckt& subckt : p.root().subckts) {
        EXPECT_EQ(subckt.ports.size(), 4u);
        EXPECT_EQ(subckt.body.order.size(), 1u);
        EXPECT_EQ(subckt.body.encrypted_blocks.size(), 1u);
    }
    EXPECT_EQ(p.root().mosfets.size(), 1u);
    ASSERT_EQ(p.root().encrypted_blocks.size(), 1u);
    EXPECT_EQ(p.root().encrypted_blocks[0].first_line, 12u); // (after a title line)
    EXPECT_EQ(p.root().encrypted_blocks[0].last_line, 14u);
    ASSERT_EQ(p.root().diagnostics.size(), 1u);
    EXPECT_EQ(p.root().diagnostics[0].kind, DiagnosticKind::Encrypted);
    const std::vector<Diagnostic>& inside = p.root().subckts[1].body.diagnostics;
    ASSERT_EQ(inside.size(), 1u);
    EXPECT_EQ(inside[0].message, "the text below `.prot Custom` is encrypted: it is not read, and "
                                 "what it defines is missing");
}

// The rows go up to the next command. `.enddata` is one, and does nothing more (decks
// `data_no_enddata*`, `data_unknown_command`, `enddata_*` of tests/hspice).
TEST(DataBlock, EndsAtTheNextCommand) {
    for (const std::string end :
         {".enddata", "  .endd d x", ".option post", ".daa foo", ".end", ""}) {
        SCOPED_TRACE(end);
        Parsed p = parse(".data d1 k,q $ names\n1,2\n* c\n\n+ .5\n  3 4 5 * c\n" + end + "\n");
        ASSERT_EQ(p.root().data.size(), 1u);
        const Data& data = p.root().data[0];
        ASSERT_EQ(data.params.size(), 2u);
        EXPECT_EQ(p.text(data.params[1]), "q");
        EXPECT_EQ(data.numbers, (std::vector<double>{1, 2, 0.5, 3, 4, 5}));
        // (`.daa` is no short form of `.data`)
        EXPECT_EQ(p.root().diagnostics.size(), end == ".daa foo" ? 1u : 0u);
    }
    EXPECT_TRUE(parse(".enddata\n.enddata x\n").root().diagnostics.empty());
}

// HSPICE stops at a word between the numbers, also of an element line after rows with no
// `.enddata` (decks `data_row_param`, `data_expression`, `data_element_line`,
// `data_no_enddata_element`). The lines of the block are no statements, so there is one error.
TEST(DataBlock, AValueThatIsNoNumber) {
    for (const std::string row : {"p", "'2*k'", "2 p", "2 'a b' 3", "+ .enddata", "r2 a b 2"}) {
        SCOPED_TRACE(row);
        Parsed p = parse(".data d1 k\n1\n" + row + "\n3\n.option post\nr1 a b 1k\n");
        EXPECT_EQ(p.root().data.size(), 0u);
        EXPECT_EQ(p.root().resistors.size(), 1u);
        ASSERT_EQ(p.root().diagnostics.size(), 1u);
        const Diagnostic& d = p.root().diagnostics[0];
        EXPECT_EQ(d.severity(), Severity::SyntaxError);
        EXPECT_NE(d.message.find("`d1`"), std::string::npos) << d.message;
        EXPECT_NE(d.message.find("`dataform`"), std::string::npos) << d.message;
        EXPECT_EQ(d.at.start, p.file().text.find(row) + row.find_first_not_of("+2 "));
        EXPECT_EQ(d.at.line, 4u);
    }
}

// The lines after the `.end` of a top file that hold more than a comment.
// Those of a section do not count: a `.lib` call can read them.
TEST(AfterEnd, LinesThatAreNotRead) {
    auto lines = [](const std::string& text) {
        return parse("R1 a 0 1\n.end\n" + text).file().after_end.lines;
    };
    EXPECT_EQ(lines(""), 0u);
    EXPECT_EQ(lines("\n* c\n  $ c\n"), 0u);
    EXPECT_EQ(lines("R2 a 0 1\n+ m=2\n\nR3 a 0 1"), 3u);
    for (const std::string lib : {".lib", ".LIB", ".li"}) {
        EXPECT_EQ(lines(lib + " tt\nR2 a 0 1\n.endl tt\nR3 a 0 1\n"), 1u) << lib;
        // a call, and a section with no `.endl`
        EXPECT_EQ(lines(lib + " 'm.lib' tt\nR3 a 0 1\n"), 2u) << lib;
        EXPECT_EQ(lines(lib + " tt\nR3 a 0 1\n"), 2u) << lib;
    }
}
