// What the output lines and the measures of a deck read (spice/output_plan.h): the analysis
// that each belongs to, the names that HSPICE finds, and the numbers. The names in the comments
// are decks of scripts/hspice_kit/outputs.
#include <gtest/gtest.h>

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "spice/circuit.h"
#include "temp_folder.h"
#include "test_kit.h"

using namespace spice;

namespace {

using std::string;

struct Built : test_kit::Built {
    explicit Built(const string& path) : test_kit::Built(path) {
        elaborate(netlist, ElabOptions(), circuit);
    }
    Circuit circuit;
};

Built build(const string& text) {
    TempFolder folder;
    return Built(folder.write("deck.sp", "* test\n" + text + "\n").string());
}

// The nodes `a`, `b` and `x1.n`, the elements `v1`, `r1`, `X1.m1`, ..., the parameters `k` and
// `vdd`, and a function
const char* const kCircuit = ".param k=2 vdd=1 last=9 twice(x)='x*2'\n"
                             ".global vcc\n"
                             "v1 a 0 1\nr1 a b 1k\nr2 b vcc 1k\nr3 vcc 0 1k\n"
                             "X1 a s\n"
                             ".subckt s P\nr4 p n 1k\nX2 n t\nm1 p n gnd 0 nch l=1u w=1u\n.ends\n"
                             ".subckt t q\nr5 q in 1k\nr6 in 0 1k\n.ends\n"
                             ".model nch nmos\n";

string number(double x) {
    char text[32];
    std::snprintf(text, sizeof text, "%.6g", x);
    return text;
}

// `tran: v(a) y=par('v(a)*2')`, a line for each output line
string outputs(const Circuit& circuit) {
    string out;
    for (const OutputPlan& plan : circuit.outputs) {
        out += (out.empty() ? "" : "\n") + plan.analysis + ":";
        for (const PlanVariable& v : plan.variables) out += " " + v.text();
    }
    return out;
}

// `tran m: trig v(a) val=1 rise=1 | targ v(b) val={m2*2}`, a line for each measure
string measures(const Circuit& circuit) {
    string out;
    for (const MeasurePlan& plan : circuit.measures) {
        out += (out.empty() ? "" : "\n") + plan.analysis + (plan.is_continuous ? "* " : " ") +
               string(plan.result) + ":";
        for (const MeasurePlan::Part& part : plan.parts) {
            out += &part == plan.parts.data() ? " " : " | ";
            out += kind_name(part.kind);
            for (const PlanVariable& v : part.variables) out += " " + v.text();
            for (const MeasureNumber& n : part.numbers) {
                out += " " + n.name + "=";
                out += n.expression.empty() ? number(n.value) : "{" + n.expression + "}";
            }
        }
    }
    return out;
}

// `error: ...` or `warning: ...`, a line for each problem of the circuit
string problems(const Circuit& circuit) {
    string out;
    for (const ElabProblem& p : circuit.problems) {
        out += (out.empty() ? "" : "\n") + string(p.is_error ? "error: " : "warning: ") + p.message;
    }
    return out;
}

using Cases = std::vector<std::pair<string, string>>; // lines, and what is expected

// What the lines give after a `.tran`, with no problem
void check(const Cases& cases) {
    for (const auto& [lines, want] : cases) {
        SCOPED_TRACE(lines);
        const Built built = build(kCircuit + string(".tran 1n 20n\n") + lines);
        const string found = outputs(built.circuit);
        EXPECT_EQ(found.empty() ? measures(built.circuit) : found, want);
        EXPECT_EQ(problems(built.circuit), "");
    }
}

struct Problem {
    string lines;
    string want;    // the outputs, else the measures
    string message; // the start of the one problem
};

void check_problem(const std::vector<Problem>& cases) {
    for (const Problem& c : cases) {
        SCOPED_TRACE(c.lines);
        const Built built = build(kCircuit + string(".tran 1n 20n\n") + c.lines);
        const string found = outputs(built.circuit);
        EXPECT_EQ(found.empty() ? measures(built.circuit) : found, c.want);
        const string all = problems(built.circuit);
        EXPECT_EQ(all.substr(0, c.message.size()), c.message);
        EXPECT_EQ(all.find('\n'), string::npos) << all;
    }
}

} // namespace

// Of a line with no analysis word: that of the last `.dc`, `.ac` or `.tran` before it, else the
// `.tran` of the deck (`out_which_analysis`)
TEST(OutputPlan, TheAnalysisOfALine) {
    const string dc = ".dc v1 0 1 1\n", tran = ".tran 1n 9n\n", ac = ".ac lin 1 1 1\n";
    for (const auto& [lines, want] : Cases{
             {dc + ".PRINT TRAN v(a)\n" + tran, "tran: v(a)"},
             {dc + ".print v(a)\n" + tran, "dc: v(a)"},
             {dc + tran + ".print v(a)\n" + ac, "tran: v(a)"},
             {".print v(a)\n" + dc + tran + ac, "tran: v(a)"},
             {tran + ".op\n.temp 25\n.print v(a)", "tran: v(a)"},
             // `out_which_analysis`
             {tran + ".if (k == 3)\n" + dc + ".endif\n.print v(a)", "tran: v(a)"},
             {tran + ".if (k == 2)\n" + dc + ".print v(a)\n.endif\n.print v(b)",
              "dc: v(a)\ndc: v(b)"},
             {dc + ".print noise onoise", "noise: onoise"},
             {tran + ".meas m max v(a)", "tran m: max v(a)"},
             {tran + ".meas dc_cont m when v(a)=1", "dc* m: when v(a) val=1"},
         }) {
        SCOPED_TRACE(lines);
        const Built built = build(kCircuit + lines);
        const string found = outputs(built.circuit);
        EXPECT_EQ(found.empty() ? measures(built.circuit) : found, want);
        EXPECT_EQ(problems(built.circuit), "");
    }
    // `out_no_analysis`
    for (const char* line : {".print v(a)", ".meas m max v(a)"}) {
        const Built built = build(kCircuit + string(line) + "\n" + dc);
        EXPECT_EQ(outputs(built.circuit) + measures(built.circuit), "");
        EXPECT_EQ(problems(built.circuit), "warning: `" + string(line) +
                                               "`: no `.dc`, `.ac` or `.tran` line is before it: "
                                               "HSPICE ignores the line");
    }
}

TEST(OutputPlan, NamesThatHspiceFinds) {
    check({
        {".print v(a) V(A,b) v(0) v(gnd) v(vcc)", "tran: v(a) V(A,b) v(0) v(gnd) v(vcc)"},
        // in instances (`out_names_found`)
        {".print v(x1.n) v(X1.X2.IN) v(x1.p) v(x1.x2.q)",
         "tran: v(x1.n) v(X1.X2.IN) v(x1.p) v(x1.x2.q)"},
        {".print v(x1.0) v(x1.vcc)", "tran: v(x1.0) v(x1.vcc)"},
        {".print i(r1) p(R1) i1(x1.m1) lx7(X1.M1) i(x1.x2.r5)",
         "tran: i(r1) p(R1) i1(x1.m1) lx7(X1.M1) i(x1.x2.r5)"},
        {".print isub(x1.p) isub(x1.x2.q) p(x1)", "tran: isub(x1.p) isub(x1.x2.q) p(x1)"},
        // a wildcard is not looked up (`out_names_not_found`)
        {".print v(*) v(x1.*) i(r?)", "tran: v(*) v(x1.*) i(r?)"},
        {".print power", "tran: power"},
        {".print ac vdb(a) idb(r1) onoise(db) s11(db)", "ac: vdb(a) idb(r1) onoise(db) s11(db)"},
        // a name of the top level can hold a `.`
        {"r9 x1.z y.1 1\n.print v(x1.z) v(y.1)", "tran: v(x1.z) v(y.1)"},
        // the node that a `.connect` keeps (`out_names_not_found`)
        {"r9 c 0 1\n.connect b c\n.print v(b)", "tran: v(b)"},
    });
}

// The other outputs of the line stay (`out_names_not_found`)
TEST(OutputPlan, NamesThatHspiceDoesNotFind) {
    const auto no_node = [](const string& line, const string& name) {
        return "warning: `" + line + "`: the circuit has no node `" + name + "`: HSPICE leaves the "
               "output out";
    };
    std::vector<Problem> cases;
    for (const char* name : {"nosuch", "x1.nosuch", "x1:n", "x1/n", "x1.gnd", "r1", "x1", "x9.n",
                             "r1.n"}) {
        const string line = ".print v(a) v(" + string(name) + ") i(r1)";
        cases.push_back({line, "tran: v(a) i(r1)", no_node(line, name)});
    }
    cases.push_back({".print v(a,nosuch)", "", no_node(".print v(a,nosuch)", "nosuch")});
    cases.push_back({"r9 c 0 1\n.connect b c\n.print v(c)", "", no_node(".print v(c)", "c")});
    const auto no_element = [](const string& line, const string& name) {
        return "warning: `" + line + "`: the circuit has no element `" + name + "`: HSPICE leaves "
               "the output out";
    };
    for (const char* name : {"nosuch", "x1.nosuch", "a", "x1:r4"}) {
        const string line = ".print v(a) i(" + string(name) + ")";
        cases.push_back({line, "tran: v(a)", no_element(line, name)});
    }
    check_problem(cases);
    check_problem({
        // `out_names_not_found`
        {".print i(x1)", "", "warning: `.print i(x1)`: `x1` is an instance"},
        {".print par('gmo(x1)*2')", "", "warning: `.print par('gmo(x1)*2')`: `x1` is an instance"},
        {".print isub(x1)", "", "warning: `.print isub(x1)`: `x1` is no port of an instance"},
        {".print isub(x1.n)", "", "warning: `.print isub(x1.n)`: `x1.n` is no port of an instance"},
        {".print v(a) vm(a)", "tran: v(a)", "warning: `.print v(a) vm(a)`: `vm` is an output of an "
                                            "`.ac`: HSPICE leaves the output out"},
        {".print power hertz", "tran: power", "warning: `.print power hertz`: `hertz` is an output "
                                              "of an `.ac`: HSPICE leaves the output out"},
        {".print s(1,1) v(a)", "tran: v(a)", "warning: `.print s(1,1) v(a)`: `s` is an output of "
                                             "an `.ac`: HSPICE leaves the output out"},
        {".meas tran m max vdb(a)", "", "warning: `.meas tran m max vdb(a)`: `vdb` is an output of "
                                        "an `.ac`: the measure fails"},
        // `meas_not_found`
        {".meas m max v(nosuch)", "", "warning: `.meas m max v(nosuch)`: the circuit has no node "
                                      "`nosuch`: the measure fails"},
        {".meas m max a", "", "warning: `.meas m max a`: `a` is no output: the measure fails"},
    });
}

TEST(OutputPlan, AnUnknownNameIsOneProblem) {
    const Built built = build(string(kCircuit) + ".tran 1n 9n\n.print v(nosuch) v(NOSUCH)\n"
                                                 ".meas m max v(Nosuch)\n.meas n min v(nosuch)\n"
                                                 ".print v(a) v(other)\n.meas o min v(other)");
    EXPECT_EQ(problems(built.circuit),
              "warning: `.print v(nosuch) v(NOSUCH)`: the circuit has no node `nosuch`: HSPICE "
              "leaves the output out; 2 more lines name it\n"
              "warning: `.print v(a) v(other)`: the circuit has no node `other`: HSPICE leaves the "
              "output out; 1 more line names it");
}

// An X line that makes no instance is an error of its own.
TEST(OutputPlan, NamesInAnInstanceThatIsNotMade) {
    const Built built = build("r1 a 0 1k\nx1 a nosuch\n.tran 1n 2n\n.print v(x1.n) i(x1.r1) v(a)");
    EXPECT_EQ(outputs(built.circuit), "tran: v(x1.n) i(x1.r1) v(a)");
    EXPECT_EQ(built.circuit.problems.size(), 1u);
}

TEST(OutputPlan, Expressions) {
    check({
        {".print y=par('v(a)*vdd*k') 'v(b)' par(k) par('k*2')",
         "tran: y=par('v(a)*1*2') par('v(b)') par('2') par('4')"},
        {".print par('twice(v(a))+time') -i(v1)", "tran: par('(v(a)*2)+time') par('-i(v1)')"},
        {".print deriv('v(a)*k')", "tran: deriv('v(a)*2')"},
        // what a simulator has for an element (`out_par_names`)
        {".print par('lx7(x1.m1)*2') par('gmo(x1.m1)*2') par('p(r1)+isub(x1.p)')",
         "tran: par('lx7(x1.m1)*2') par('gmo(x1.m1)*2') par('p(r1)+isub(x1.p)')"},
        // the label of another output, also of a later one, and the result of a measure
        {".print par('y*2') par('m+1')\n.print Y=par('v(a)')\n.meas m max v(a)",
         "tran: par('y*2') par('m+1')\ntran: Y=par('v(a)')"},
        // a parameter with the same name wins
        {".print par('k*2') k=par('v(a)')", "tran: par('4') k=par('v(a)')"},
    });
    check_problem({
        // `out_par_not_found`
        {".print v(a) par('v(a)*nosuch')", "tran: v(a)",
         "warning: `.print v(a) par('v(a)*nosuch')`: undefined parameter `nosuch`: HSPICE leaves "
         "the output out"},
        {".print v(a) par('v(nosuch)*2')", "tran: v(a)",
         "warning: `.print v(a) par('v(nosuch)*2')`: the circuit has no node `nosuch`: HSPICE "
         "leaves the output out"},
        {".print par('v(a)*lx7(nosuch)')", "",
         "warning: `.print par('v(a)*lx7(nosuch)')`: the circuit has no element `nosuch`"},
        {".print par('p(nosuch)*2')", "",
         "warning: `.print par('p(nosuch)*2')`: the circuit has no element `nosuch`"},
        {".print par('isub(x1.n)*2')", "",
         "warning: `.print par('isub(x1.n)*2')`: `x1.n` is no port of an instance"},
        // `out_par_unknown_function`: HSPICE stops
        {".print par('nofun(v(a))')", "",
         "error: `.print par('nofun(v(a))')`: unknown function `nofun`"},
        // `gmo` is a function of an element only (`out_par_no_element`)
        {".print par('gmo(nosuch)*2')", "",
         "error: `.print par('gmo(nosuch)*2')`: unknown function `gmo`"},
        {".print par('v(a)*')", "", "error: `.print par('v(a)*')`: "},
    });
}

// `meas_numbers`
TEST(MeasurePlan, Numbers) {
    check({
        {".meas tran M trig v(a) VAL='vdd/2' rise=k td=1n targ v(b)=vdd fall=last",
         "tran M: trig v(a) val=0.5 rise=2 td=1e-09 | targ v(b) val=1 fall=-1"},
        {".meas m trig at='k*1n' targ v(b) val=0.5 cross=1.5 td=trig reverse",
         "tran m: trig at=2e-09 | targ v(b) val=0.5 cross=1 td={trig} reverse=1"},
        {".meas m find v(b) when v(a)=v(b) rise=1",
         "tran m: find v(b) | when v(a) v(b) rise=1"},
        {".meas m avg par('v(a)*k') from=0 to='k*4n' goal=vdd weight=2",
         "tran m: avg par('v(a)*2') from=0 to=8e-09 goal=1 weight=2"},
        {".meas m when v(a)='v(b)*k'", "tran m: when v(a) val={v(b)*2}"},
        // of a key the last one counts, and of the edges
        {".meas m trig v(a) val=1 val=2 rise=1 fall=3 targ at=2n",
         "tran m: trig v(a) val=2 fall=3 | targ at=2e-09"},
        // the last one, and the one before it (`meas_edges`)
        {".meas m when v(a)=1 cross=-1", "tran m: when v(a) val=1 cross=-1"},
        {".meas m when v(a)=1 cross=-2", "tran m: when v(a) val=1 cross=-2"},
    });
    check_problem({
        // `meas_edges`
        {".meas m when v(a)=1 rise=0", "tran m: when v(a) val=1 rise=1",
         "warning: `.meas m when v(a)=1 rise=0`: HSPICE takes `rise=1` for `rise=0`"},
        {".meas m when v(a)=1 rise=-3", "tran m: when v(a) val=1 rise=1",
         "warning: `.meas m when v(a)=1 rise=-3`: HSPICE takes `rise=1` for `rise=-3`"},
        // `meas_not_found`
        {".meas m max v(a) from=nosuch", "",
         "warning: `.meas m max v(a) from=nosuch`: undefined parameter `nosuch`: HSPICE ignores "
         "the measure"},
        {".meas m when v(a)=1 rise=first", "",
         "warning: `.meas m when v(a)=1 rise=first`: undefined parameter `first`: HSPICE ignores "
         "the measure"},
        {".meas m max v(a) from='nofun(1)'", "",
         "error: `.meas m max v(a) from='nofun(1)'`: unknown function `nofun`"},
    });
}

// `meas_numbers`, `meas_not_found`
TEST(MeasurePlan, ResultsOfOtherMeasures) {
    check({
        {".meas m1 max v(a) from=T1 to='t1*k'\n.meas t1 when v(a)=0.5",
         "tran m1: max v(a) from={t1} to={t1*2}\ntran t1: when v(a) val=0.5"},
        {".meas m1 max v(a)\n.meas m2 param='twice(m1)-k'",
         "tran m1: max v(a)\ntran m2: param param={(m1*2)-2}"},
        {".meas k max v(a)\n.meas m2 param='k*2'", "tran k: max v(a)\ntran m2: param param=4"},
        {".meas op m param='k*2'", "op m: param param=4"},
    });
    check_problem({
        {".meas m max v(a)\n.meas m min v(b)\n.meas n max v(a)",
         "tran m: min v(b)\ntran n: max v(a)",
         "warning: `.meas m max v(a)`: a later measure has the same result `m`: HSPICE ignores "
         "this one"},
        // `meas_name_twice_case`
        {".meas m max v(a)\n.meas M min v(b)", "tran M: min v(b)",
         "error: `.meas M min v(b)`: another measure has the result `m`: HSPICE stops at a second "
         "one in another letter case"},
        // `meas_param_unknown_function`, `meas_op`
        {".meas n max v(a)\n.meas m param='nofun(n)'", "tran n: max v(a)",
         "error: `.meas m param='nofun(n)'`: unknown function `nofun`"},
        {".meas op m find v(a) at=0", "",
         "error: `.meas op m find v(a) at=0`: a `.meas op` takes only `param=`"},
        // `meas_not_found`
        {".meas m param='v(a)*2'", "tran m: param param={v(a)*2}",
         "warning: `.meas m param='v(a)*2'`: HSPICE takes the last point of what a `param=` reads "
         "of the simulation"},
    });
}

// HSPICE reads a line of a body in each instance (`out_in_a_body`), which the
// circuit does not have.
TEST(OutputPlan, LinesInABody) {
    const Built built = build("r1 a 0 1k\nx1 a s\n.subckt s p\nr1 p 0 1\n.print v(p)\n"
                              ".meas m max v(p)\n.ends\n.tran 1n 2n\n.print v(a)");
    EXPECT_EQ(outputs(built.circuit), "tran: v(a)");
    EXPECT_EQ(measures(built.circuit), "");
    EXPECT_EQ(problems(built.circuit),
              "warning: `.print v(p)`: in the body of a subckt, HSPICE reads the line in each "
              "instance: it is not read here\n"
              "warning: `.meas m max v(p)`: in the body of a subckt, HSPICE reads the line in each "
              "instance: it is not read here");
}
