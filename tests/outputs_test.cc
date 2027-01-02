// What the parser reads of the output lines (`.print`, `.probe`, `.plot`, `.graph`) and of
// the measures (`.meas`). The names in the comments are decks of tests/hspice.
#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

#include "spice/parser.h"
#include "temp_folder.h"

using namespace spice;

namespace {

using std::string;

struct Parsed {
    Deck deck;
    const SourceFile& file() const { return *deck.files[deck.top_files[0]]; }
    const Scope& root() const { return file().root; }
    string text(Span span) const { return string(text_of(file().text, span)); }
};

Parsed parse(const string& text) {
    TempFolder folder;
    Parsed parsed;
    parsed.deck = parse_deck({folder.write("deck.sp", "* test\n" + text + "\n").string()});
    return parsed;
}

// `y=par{v(a)*2}`: an expression is in braces
string shown(const Parsed& p, const OutputVariable& v) {
    string out = v.label.is_set() ? p.text(v.label) + "=" : "";
    if (v.function.is_set()) out += p.text(v.function);
    for (const Span& name : v.names) out += (&name == v.names.data() ? "(" : ",") + p.text(name);
    if (!v.names.empty()) out += ")";
    if (v.expression.is_set()) out += "{" + p.text(v.expression.text()) + "}";
    return out;
}

// `tran: v(a) i(r1)`; `-` for no analysis word
string shown(const Parsed& p, const Output& line) {
    string out = (line.analysis.is_set() ? p.text(line.analysis) : "-") + ":";
    for (const OutputVariable& v : line.variables) out += " " + shown(p, v);
    return out;
}

// `tran delay: trig v(a) val=0.5 rise=1 | targ v(b) val=0.5 fall=1`
string shown(const Parsed& p, const Measure& m) {
    static const char* const kNames[] = {"trig",   "targ",  "find", "when", "deriv", "avg",
                                         "em_avg", "integ", "min",  "max",  "pp",    "rms",
                                         "err1",   "err2",  "err3", "param"};
    string out = (m.analysis.is_set() ? p.text(m.analysis) : "-") + " " + p.text(m.result) + ":";
    for (const MeasurePart& part : m.parts) {
        out += &part == m.parts.data() ? " " : " | ";
        out += kNames[static_cast<int>(part.kind)];
        for (const OutputVariable& v : part.variables) out += " " + shown(p, v);
        for (const KeyValue& kv : part.params) {
            out += " " + (kv.key.is_set() ? p.text(kv.key) : "");
            if (kv.value.is_set()) out += "=" + p.text(kv.value.written());
        }
    }
    return out;
}

// The outputs and the measures of `line`, then its diagnostics, `error` or `warning`
string read(const string& line) {
    const Parsed p = parse(line);
    string out;
    for (const Output& output : p.root().outputs) out += shown(p, output);
    for (const Measure& measure : p.root().measures) out += shown(p, measure);
    for (const Diagnostic& d : p.root().diagnostics) {
        out += d.is_warning() ? " [warning]" : "[error]";
    }
    return out;
}

using Cases = std::vector<std::pair<string, string>>; // a line, and what it reads as

void expect(const Cases& cases) {
    for (const auto& [line, want] : cases) EXPECT_EQ(read(line), want) << line;
}

} // namespace

// ---------------------------------------------------------------- outputs

TEST(ParsedOutput, Variables) {
    expect({
        {".print tran v(a) i(r1)", "tran: v(a) i(r1)"},
        {".PRINT TRAN V(A) I(R1)", "TRAN: V(A) I(R1)"},
        {".probe v(a)", "-: v(a)"},
        {".graph dc i1(m1) lx7(m1) isub(x1.p) p(r1)", "dc: i1(m1) lx7(m1) isub(x1.p) p(r1)"},
        {".print ac vdb(a,b) vp(b) onoise(db)", "ac: vdb(a,b) vp(b) onoise(db)"},
        // spaces, commas, or nothing between the outputs and in their parentheses
        // (`out_forms`)
        {".print tran v ( a , b ),v(a b)i(r1)", "tran: v(a,b) v(a,b) i(r1)"},
        {".print tran v('a') v(\"b\")", "tran: v(a) v(b)"},
        {".print tran v(a)\n* note\n+ v(b) $ note", "tran: v(a) v(b)"},
        // a `*` in the parentheses is a wildcard, after them it starts a comment
        {".probe tran v(*) i(x1.*) v(n?) v(*:g)", "tran: v(*) i(x1.*) v(n?) v(*:g)"},
        {".print tran v(a)*2 i(r1)", "tran: v(a)"},
        // words alone
        {".print tran v(a) power v(b)", "tran: v(a) power v(b)"},
        {".print noise onoise inoise", "noise: onoise inoise"},
        // no output at all, which HSPICE says at the analysis
        {".print tran", "tran:"},
    });
}

TEST(ParsedOutput, Expressions) {
    expect({
        {".print tran par('v(a)*2') 'v(b)' par(\"v(a)\")", "tran: par{v(a)*2} {v(b)} par{v(a)}"},
        {".print tran par(k) deriv('v(a)') integ('v(a)')", "tran: par{k} deriv{v(a)} integ{v(a)}"},
        {".print tran y=par('v(a)*2') z = 'v(b)' w=v(c)", "tran: y=par{v(a)*2} z={v(b)} w=v(c)"},
        {".print tran -i(v1) v(a)-v(b)", "tran: {-i(v1)} v(a) {-v(b)}"},
        {".print tran x = par ( 'v(a)' )", "tran: x=par{v(a)}"},
    });
}

// The limits of a `.plot`, and numbers, say nothing (`out_plot_limits`, `out_number_between`)
TEST(ParsedOutput, Limits) {
    expect({
        {".plot ac vdb(a) (0,80) vp(a) (-180,180)", "ac: vdb(a) vp(a)"},
        {".plot tran v(a)(0,5)v(b)(0,5)", "tran: v(a) v(b)"},
        {".print tran v(a) 5 v(b)", "tran: v(a) v(b)"},
        {".print tran power (0,5) v(a)", "tran: power v(a)"},
    });
}

// HSPICE ignores a part of the line, with a warning
TEST(ParsedOutput, PartIgnored) {
    expect({
        // from a word that is no output on (`out_word_middle`, `out_csv`)
        {".print tran v(a) k v(b)", "tran: v(a) [warning]"},
        {".print dc tran v(a)", "dc: [warning]"},
        {".print tran format=csv file=x.csv v(a)", "tran: [warning]"},
        {".probe v1#branch v(a)", "-: [warning]"},
        {".print tran v(a,b,c) v(b)", "tran: v(a,b) [warning]"},
        // a function with nothing in parentheses is ignored alone (`out_dc_v1`)
        {".print dc v1 v(a)", "dc: v(a) [warning]"},
        // the whole line, at what does not read (`out_sum`, `out_probe_syntax`)
        {".print tran v(a)+v(b)", "tran: [warning]"},
        {".print tran v(a) v()", "tran: [warning]"},
        {".print tran v(a) par(v(b)*2)", "tran: [warning]"},
        {".print tran v(a) (v(b))", "tran: [warning]"},
        {".print tran v(a", "tran: [warning]"},
        {".print tran i(r1,r2)", "tran: [warning]"},
        {".print tran v(b) 2*v(a)", "tran: [warning]"},
        {".print tran v({a})", "tran: [warning]"},
        {".print", "-: [warning]"},
        {".probe   ", "-: [warning]"},
    });
}

// HSPICE stops
TEST(ParsedOutput, Rejected) {
    expect({
        {".plot tran v(a)+v(b)", "[error]"},
        {".print tran precision=3 v(a)", "[error]"},
        {".print tran v(a) 'v(b)", "[error]"},
    });
}

// --------------------------------------------------------------- measures

TEST(ParsedMeasure, Interval) {
    expect({
        {".meas tran d trig v(a) val=0.5 rise=1 targ v(b) val='k*2' fall=last",
         "tran d: trig v(a) val=0.5 rise=1 | targ v(b) val='k*2' fall=last"},
        {".MEASURE TRAN D TRIG V (A) RISE = 1 TD=5N VAL = 0.5 TARG V(B) VAL=0.5*VDD CROSS=2",
         "TRAN D: trig V(A) RISE=1 TD=5N VAL=0.5 | targ V(B) VAL=0.5*VDD CROSS=2"},
        {".mea tran d trig at=1n targ at=9n", "tran d: trig at=1n | targ at=9n"},
        // without the `=`, and as ngspice has it (`meas_no_equals`, `meas_trig_equals`)
        {".meas tran d trig v(a) val 0.5 rise 1 targ v(b)=0.25 rise=1 reverse",
         "tran d: trig v(a) val=0.5 rise=1 | targ v(b) =0.25 rise=1 reverse"},
    });
}

TEST(ParsedMeasure, FindAndWhen) {
    expect({
        {".meas tran m when v(a)=0.5 cross=1", "tran m: when v(a) =0.5 cross=1"},
        {".meas tran m when v(a)=v(b)", "tran m: when v(a) v(b)"},
        {".meas ac m when vdb(b) = -3 fall=1", "ac m: when vdb(b) =-3 fall=1"},
        {".meas tran m when par('v(a)-v(b)')='k/2'", "tran m: when par{v(a)-v(b)} ='k/2'"},
        {".meas tran m find v(b) at=5n", "tran m: find v(b) at=5n"},
        {".meas dc m find i(v1) when v(a)=1 rise=1", "dc m: find i(v1) | when v(a) =1 rise=1"},
        {".meas dc_cont m derivative v(a) when v(a)=1", "dc_cont m: deriv v(a) | when v(a) =1"},
        {".meas tran m deriv v(a) at=5n", "tran m: deriv v(a) at=5n"},
    });
}

TEST(ParsedMeasure, Functions) {
    expect({
        {".meas tran m avg v(a) from=0 to=4n", "tran m: avg v(a) from=0 to=4n"},
        {".meas tran m max v(a), from 2n, to 4n", "tran m: max v(a) from=2n to=4n"},
        {".meas m integral i(v1)", "- m: integ i(v1)"},
        {".meas tran m pp v(a,b) goal=1 weight=2", "tran m: pp v(a,b) goal=1 weight=2"},
        {".meas tran m rms 'v(a)*2'", "tran m: rms {v(a)*2}"},
        {".meas tran m avg power", "tran m: avg power"},
        {".meas tran m err v(a) v(b) ymin=0.1", "tran m: err1 v(a) v(b) ymin=0.1"},
        // a `*` starts a comment (`meas_star_two`)
        {".meas tran m max v(a)*v(b) from=0", "tran m: max v(a)"},
        // the measure of a word that is no output fails, with a warning (`meas_max_node`)
        {".meas tran m max a", "tran m: max a"},
        {".meas tran m max", "tran m: max"},
    });
}

TEST(ParsedMeasure, Param) {
    expect({
        {".meas tran m param='m1*2'", "tran m: param param='m1*2'"},
        {".meas m param = \"(a > 1) ? 1 : 0\" goal=1",
         "- m: param param=\"(a > 1) ? 1 : 0\" goal=1"},
        {".meas tran m param=m1*2", "tran m: param param=m1*2"},
        {".meas tran pdp=param('pw*delay')", "tran pdp: param param='pw*delay'"},
    });
}

// The first word is the analysis when it is one, and the next word the result, whatever it is
// (`meas_name_keyword`, `meas_name_analysis`)
TEST(ParsedMeasure, Result) {
    expect({
        {".meas tran max max v(a)", "tran max: max v(a)"},
        {".meas tran dc max v(a)", "tran dc: max v(a)"},
        {".meas tran 'm1' max v(a)", "tran m1: max v(a)"},
        {".meas tran m.1-x[2] max v(a)", "tran m.1-x[2]: max v(a)"},
    });
}

// HSPICE stops at a line that does not read
TEST(ParsedMeasure, Rejected) {
    for (const char* line : {
             ".meas",
             ".meas tran",
             ".meas tran m",
             ".meas tran max v(a)",
             ".meas tran 1m max v(a)",
             ".meas foo m max v(a)",
             ".meas tran m foo v(a)",
             ".meas tran m max v(a) foo",
             ".meas tran m max v(a) foo=1",
             ".meas tran m max v(a) v(b)",
             ".meas tran m max(v(a))",
             ".meas tran m avg(i(v1)*-v(a)) from=0",
             ".meas tran m max -v(a)",
             ".meas tran m max v(a)*2",
             ".meas tran m max v(a)-v(b)",
             ".meas tran m find v(a)",
             ".meas tran m deriv v(a)",
             ".meas tran m when v(a)",
             ".meas tran m when 'v(a)=0.5'",
             ".meas tran m when v(a)=0.5 find v(b)",
             ".meas tran m targ v(a) val=1 trig v(b) val=1",
             ".meas tran m trig v(a) val=1 targ v(b) val=1 targ v(b) val=2",
             ".meas tran m=max v(a)",
             ".meas tran m='m1*2'",
             ".meas tran m param par('m1*2')",
             ".meas tran m param=(m1*2)",
             ".meas tran m max v({a})",
             ".meas tran m max 'v(a)",
         }) {
        EXPECT_EQ(read(line), "[error]") << line;
    }
}
