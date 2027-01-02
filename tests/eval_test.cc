// The evaluator on its own: the limits of an expression, the levels of
// parameters, the rules measured on HSPICE that reject a text, the trace of
// where a value comes from, and the numbers as the tools print them. The
// rules of whole decks are tested through the outputs of the tools
// (tests/decks/).
#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "hier/walk.h"
#include "spice/eval.h"
#include "spice/levels.h"
#include "spice/parser.h"
#include "test_kit.h"
#include "text/number_text.h"

namespace {

using namespace spice;
using Kind = EvalError::Kind;
using test_kit::close; // for values that pass through a decimal scale

// `count` times `text`
std::string repeat(const std::string& text, int count) {
    std::string out;
    for (int k = 0; k < count; ++k) out += text;
    return out;
}

bool gives(const EvalResult& result, double value) { return result.ok && result.value == value; }
bool fails(const EvalResult& result, Kind kind) { return !result.ok && result.error.kind == kind; }
bool fails(const EvalResult& result, Kind kind, const std::string& name) {
    return fails(result, kind) && result.error.name == name;
}

bool fails(const EvalResult& result, Kind kind, const std::string& name,
           const std::string& detail) {
    return fails(result, kind, name) && result.error.detail == detail;
}

// The steps of a trace in short: `name@height=value` (`!` for an error),
// one more space in front at each depth, and the notes as `kind:name`.
std::vector<std::string> outline(const Trace& trace) {
    std::vector<std::string> lines;
    for (const TraceStep& step : trace.steps) {
        std::string line(step.depth, ' ');
        switch (step.kind) {
        case TraceStep::Kind::Read:
        case TraceStep::Kind::Call:
            line += step.name + "@" + std::to_string(step.height) + "=" +
                    (step.value.ok ? short_text(step.value.value) : "!");
            break;
        case TraceStep::Kind::Nominal: line += "nominal:" + step.name; break;
        case TraceStep::Kind::Zero: line += "zero:" + step.name; break;
        case TraceStep::Kind::OutOfRange: line += "range:" + step.name; break;
        case TraceStep::Kind::FarRead: line += "far:" + step.name; break;
        }
        lines.push_back(line);
    }
    return lines;
}

using Lines = std::vector<std::string>;

// The result of a condition: 1 when it holds, 0 when not, -1 on an error.
int holds(const ParamScope& scope, const std::string& text) {
    bool holds = false;
    EvalError error;
    if (!scope.condition(text, holds, error)) return -1;
    return holds ? 1 : 0;
}

// The value of `text` with the parameter `z` = 0; not a number on an error
double val(const std::string& text) {
    ParamScope s(ParHier::Global);
    s.define("z", ValueRef::of_number(0), {});
    const EvalResult result = s.eval_text(text);
    return result.ok ? result.value : std::numeric_limits<double>::quiet_NaN();
}

EvalResult result_of(const std::string& text) {
    return ParamScope(ParHier::Global).eval_text(text);
}

} // namespace

// A long expression must not end the process: its length is not a depth.
TEST(Eval, LongChainsOfOperators) {
    ParamScope s(ParHier::Global);
    const int n = 200000;
    EXPECT_TRUE(gives(s.eval_text("1" + repeat("+1", n)), n + 1));
    EXPECT_TRUE(gives(s.eval_text("1" + repeat("*1", n)), 1));
    EXPECT_TRUE(gives(s.eval_text("2" + repeat("**1", n)), 2));
    EXPECT_TRUE(gives(s.eval_text("1" + repeat("&&1", n)), 1));
    // (left to right)
    EXPECT_TRUE(gives(s.eval_text("10-3-2"), 5));
    EXPECT_TRUE(gives(s.eval_text("8/2/2"), 2));
    // (the right side of `&&` and `||` is not read when the left decides)
    EXPECT_TRUE(gives(s.eval_text("0&&nope&&nope"), 0));
    EXPECT_TRUE(gives(s.eval_text("1||nope||nope"), 1));
    EXPECT_TRUE(fails(s.eval_text("1&&0||nope"), Kind::Undefined, "nope"));
}

// An expression nested too deep is an error, and a long chain of
// parameters has a value.
TEST(Eval, DepthLimits) {
    ParamScope s(ParHier::Global);
    EXPECT_TRUE(fails(s.eval_text(repeat("(", 100000) + "1" + repeat(")", 100000)), Kind::Syntax));
    EXPECT_TRUE(fails(s.eval_text(repeat("-(", 100000) + "1" + repeat(")", 100000)), Kind::Syntax));
    for (int k = 0; k < 10000; ++k) {
        std::string value = "p" + std::to_string(k + 1) + "+1";
        s.define("p" + std::to_string(k), ValueRef::of_expr(value), {});
    }
    s.define("p10000", ValueRef::of_number(0), {});
    EXPECT_TRUE(gives(s.get("p0"), 10000));
    EXPECT_TRUE(gives(s.get("p9950"), 50));
}

TEST(Eval, Errors) {
    ParamScope s(ParHier::Global);
    s.define("a", ValueRef::of_expr("q+1"), {});
    s.define("x", ValueRef::of_expr("y"), {});
    s.define("y", ValueRef::of_expr("x"), {});
    EXPECT_TRUE(fails(s.get("a"), Kind::Undefined, "q"));
    EXPECT_TRUE(fails(s.get("x"), Kind::Recursive, "x"));
    EXPECT_TRUE(fails(s.get("nope"), Kind::Undefined, "nope"));
    EXPECT_TRUE(fails(s.eval_text("2*"), Kind::Syntax));
    EXPECT_TRUE(fails(s.eval_text("(1"), Kind::Syntax));
    EXPECT_TRUE(fails(s.eval_text("1 2"), Kind::Syntax));
    // An operand has one sign at most, also with a space after it (decks `signs_*` and
    // `minus_minus` of tests/hspice)
    for (const char* text : {"--2", "- - 2", "10*--2", "10 * - - 2", "10---2", "10 - - - 2",
                             "10 + + + 2", "10 - + - 2", "10 - (- - 2)", "2**- -3", "abs(- -2)",
                             "1 ? - -2 : 3", "!!1", "-!0", "!-1"}) {
        SCOPED_TRACE(text);
        EXPECT_TRUE(fails(s.eval_text(text), Kind::Syntax));
    }
    EXPECT_TRUE(fails(s.eval_text("f(1)"), Kind::UnknownFunction, "f"));
    EXPECT_TRUE(fails(s.eval_text("max(1,2,3)"), Kind::Arguments, "max"));
    s.define_function("area", {"w", "l"}, ValueRef::of_expr("w*l"), {});
    EXPECT_TRUE(fails(s.eval_text("area(1)"), Kind::Arguments, "area", "2"));
    EXPECT_TRUE(fails(s.eval_text("2*v(Out+, 0)"), Kind::NotStatic, "v(out+,0)"));
    EXPECT_EQ(s.get("a").error.message(), "undefined parameter `q`");
    EXPECT_EQ(s.get("x").error.message(), "parameter `x` depends on itself");
}

// In a value `hertz` is the frequency of the simulation, also where a parameter has this name. A
// condition reads the parameter. An argument and a function can have the name (decks
// `reserved_hertz*` of tests/hspice).
TEST(Eval, AParameterNamedHertz) {
    ParamScope s(ParHier::Global);
    s.define("hertz", ValueRef::of_number(5), {});
    s.define("q", ValueRef::of_expr("hertz*2"), {});
    s.define_function("f", {"x"}, ValueRef::of_expr("x*hertz+x"), {});
    s.define_function("g", {"hertz"}, ValueRef::of_expr("hertz*2"), {});
    s.define_function("hertz", {"x"}, ValueRef::of_expr("x*3"), {});
    EXPECT_TRUE(gives(s.eval_text("hertz*1k+1k"), 1000));
    EXPECT_TRUE(gives(s.get("q"), 0));
    EXPECT_TRUE(gives(s.eval_text("f(1k)"), 1000));
    EXPECT_TRUE(gives(s.eval_text("g(500)"), 1000));
    EXPECT_TRUE(gives(s.eval_text("hertz(500)"), 1500));
    std::string expression;
    EXPECT_TRUE(s.eval_for_simulator(ValueRef::of_expr("HERTZ+1k"), expression).ok);
    EXPECT_EQ(expression, "hertz+1000");
    bool holds = false;
    EvalError error;
    EXPECT_TRUE(s.condition("hertz==5", holds, error));
    EXPECT_TRUE(holds);
}

// A value that reads what only a simulation knows is the text of its
// expression, with the parameters as numbers and the functions written out.
TEST(Eval, ExpressionsOfASimulation) {
    ParamScope top(ParHier::Global);
    top.define("r0", ValueRef::of_expr("1k"), {});
    top.define("low", ValueRef::of_number(-2), {});
    top.define("late", ValueRef::of_expr("time+1"), {});
    top.define("out", ValueRef::of_expr("v(a)"), {});
    top.define("huge", ValueRef::of_number(1e300), {});
    top.define_function("sq", {"x"}, ValueRef::of_expr("x*x"), {});
    top.define_function("ramp", {"k"}, ValueRef::of_expr("k*time/r0"), {});
    top.define_function("bias", {"x"}, ValueRef::of_expr("x*v(a)"), {});
    top.define_function("again", {"x"}, ValueRef::of_expr("again(x)"), {});
    top.define_function("two0", {"x"}, ValueRef::of_expr("x+x"), {});
    for (int k = 1; k < 40; ++k) {
        const std::string below = "two" + std::to_string(k - 1) + "(x)";
        top.define_function("two" + std::to_string(k), {"x"},
                            ValueRef::of_expr(below + "+" + below), {});
        // the argument doubles at each call
        top.define_function("wide" + std::to_string(k), {"x"},
                            ValueRef::of_expr("wide" + std::to_string(k - 1) + "(x+x)"), {});
    }
    top.define_function("wide0", {"x"}, ValueRef::of_expr("x"), {});
    top.define("late_ramp", ValueRef::of_expr("ramp(r0)"), {});
    // `=` and the number, `!` and the message, or the expression
    auto text = [&](const std::string& value) {
        std::string expression;
        const EvalResult result = top.eval_for_simulator(ValueRef::of_expr(value), expression);
        if (!result.ok) return "!" + result.error.message();
        return expression.empty() ? "=" + short_number(result.value) : expression;
    };
    EXPECT_EQ(text("r0*2"), "=2000");
    EXPECT_EQ(text("r0*(1 + v(a, B))"), "1000*(1+v(a,b))");
    EXPECT_EQ(text("V(In+, n[3]) / r0"), "v(in+,n[3])/1000");
    EXPECT_EQ(text("-i(X1.V1) + low*time"), "(-i(x1.v1))+((-2)*time)");
    EXPECT_EQ(text("sq(v(1)) - sq(3)"), "(v(1)*v(1))-9");
    EXPECT_EQ(text("max(ramp(2), 0.1)"), "max(2*time/1000,0.1)");
    // (only what the value chosen reads is read)
    EXPECT_EQ(text("low>0 ? nowhere : v(a)"), "v(a)");
    EXPECT_EQ(text("v(a)>low ? r0 : 1"), "(v(a)>(-2))?1000:1");
    EXPECT_EQ(text("0 && v(a)"), "=0");
    EXPECT_EQ(text("v(a) && 0"), "v(a)&&0");
    // The `time` of a `.param` is 0 (deck `eff_top_time`)
    EXPECT_EQ(text("late"), "=1");
    EXPECT_EQ(text("late*hertz"), "1*hertz");
    // (also of a call that the expression has too)
    EXPECT_EQ(text("late_ramp + ramp(r0)"), "0+(1000*time/1000)");
    EXPECT_EQ(text("ramp(r0) + late_ramp"), "(1000*time/1000)+0");
    // Errors: the nodes of another text are not those of the line
    EXPECT_EQ(text("out*2"), "!`v(a)` is only known during a simulation");
    EXPECT_EQ(text("bias(2)"), "!`v(a)` is only known during a simulation");
    EXPECT_EQ(text("nowhere*v(a)"), "!undefined parameter `nowhere`");
    EXPECT_EQ(text("nof(v(a))"), "!unknown function `nof`");
    EXPECT_EQ(text("max(v(a))"), "!`max` takes 2 argument(s), but 1 were given");
    EXPECT_EQ(text("v(a)*(huge*huge)"), "!`1e300*1e300` is not a finite number");
    EXPECT_EQ(text("again(v(a))").substr(0, 11), "!calls of t");
    EXPECT_EQ(text("two39(v(a))").substr(0, 11), "!the calls ");
    EXPECT_EQ(text("wide39(v(a))").substr(0, 11), "!the calls ");
    EXPECT_EQ(text("v(a"), "!`(` without `)` at offset 3 in `v(a`");
}

// The expression has the value of the text that it stands for at any time.
TEST(Eval, AnExpressionHasTheValueOfItsText) {
    auto define = [](ParamScope& top) {
        top.define("p", ValueRef::of_expr("0.1+0.2"), {});
        top.define("q", ValueRef::of_expr("-p/3"), {});
        top.define_function("f", {"x", "y"}, ValueRef::of_expr("x > y ? x-y*time : -y**2"), {});
        top.define_function("g", {"x"}, ValueRef::of_expr("f(x, q) + f(time, x) / p"), {});
    };
    ParamScope top(ParHier::Global);
    define(top);
    for (const char* text : {"time",
                             "-time",
                             "p-time-q",
                             "p-(time-q)",
                             "2**time**p",
                             "-time**2",
                             "(-time)**2",
                             "time*-q",
                             "q**time",
                             "(p+q)*time/p*2",
                             "!time",
                             "!(time>p)",
                             "time>q && p",
                             "q || time",
                             "time && q || p<time",
                             "time==p ? q : g(p)",
                             "(time>p ? 1 : 2) * q",
                             "g(time)*g(q)",
                             "min(time, p) + max(q, 2*time)",
                             "pow(time, 3) - sin(q*time)",
                             "f(p, q)",
                             "f(q, p)",
                             "p*(q ? time : 1)",
                             "-(-(q*time))",
                             "1e-15*time*1e15",
                             "f(time, f(q, time))"}) {
        SCOPED_TRACE(text);
        std::string expression;
        const EvalResult result = top.eval_for_simulator(ValueRef::of_expr(text), expression);
        ASSERT_TRUE(result.ok) << result.error.message();
        for (double time : {0.0, 0.3, -1.5, 7e9}) {
            ParamScope now(ParHier::Global);
            define(now);
            now.define("time", ValueRef::of_number(time), {});
            ParamScope alone(ParHier::Global);
            alone.define("time", ValueRef::of_number(time), {});
            const EvalResult written = now.eval_text(text);
            const EvalResult reduced = expression.empty() ? result : alone.eval_text(expression);
            EXPECT_EQ(written.ok, reduced.ok) << expression << " at " << time;
            EXPECT_EQ(written.value, reduced.value) << expression << " at " << time;
        }
    }
}

TEST(Eval, NamesIgnoreCaseAndUserFunctionsHideBuiltIns) {
    ParamScope s(ParHier::Global);
    s.define("Wn", ValueRef::of_number(2), {});
    s.define_function("area", {"w", "l"}, ValueRef::of_expr("w*l"), {});
    s.define_function("max", {"a", "b"}, ValueRef::of_expr("a+b"), {});
    EXPECT_TRUE(s.defines("WN"));
    EXPECT_FALSE(s.defines("area"));
    EXPECT_TRUE(gives(s.get("wN"), 2));
    EXPECT_TRUE(gives(s.eval_text("AREA(wn, 3)"), 6));
    s.define_function("five", {"x"}, ValueRef::of_number(5), {});
    EXPECT_TRUE(gives(s.eval_text("max(1, 2)"), 3));
    EXPECT_TRUE(gives(s.eval_text("min(1, 2)"), 1));
    EXPECT_TRUE(gives(s.eval_text("five(1)"), 5));
    EXPECT_TRUE(gives(s.eval(ValueRef::of_number(7)), 7));
    EXPECT_TRUE(gives(s.eval(ValueRef::of_expr("wn+1")), 3));
}

// Which definition of a name a level reads: the value on the X line, then
// the `.param` of the subckt, then its default; with `parhier=global`, the
// levels above come first.
TEST(Eval, Parhier) {
    for (ParHier parhier : {ParHier::Local, ParHier::Global}) {
        bool local = parhier == ParHier::Local;
        SCOPED_TRACE(local ? "parhier=local" : "parhier=global");
        ParamScope top(parhier);
        top.define("w", ValueRef::of_number(1), {});
        top.define("only_top", ValueRef::of_number(5), {});

        ParamScope child = top.child();
        child.define("w", ValueRef::of_number(2), {});
        child.define("l", ValueRef::of_number(3), {});
        child.define("sum", ValueRef::of_expr("w+l"), {});
        EXPECT_TRUE(gives(child.get("w"), local ? 2 : 1));
        EXPECT_TRUE(gives(child.get("sum"), local ? 5 : 4));
        EXPECT_TRUE(gives(child.get("only_top"), 5));
        EXPECT_TRUE(gives(top.get("w"), 1));
        EXPECT_TRUE(fails(top.get("l"), Kind::Undefined, "l"));

        // a value on the X line hides the `.param` of the subckt, and its
        // text reads the names as the level of the subckt does
        child.pass("l", ValueRef::of_expr("w*10"), {});
        EXPECT_TRUE(gives(child.get("l"), local ? 20 : 10));
        EXPECT_TRUE(gives(child.get("sum"), local ? 22 : 11));
    }
}

// A value passed that leads back to itself is read as a whole at the
// level above, and a text that reads its own name reads it above.
TEST(Eval, LoopsOfAValuePassed) {
    ParamScope top(ParHier::Local);
    top.define("v", ValueRef::of_number(7), {});
    top.define_function("w", {"x"}, ValueRef::of_expr("x"), {});
    ParamScope child = top.child();
    child.pass("a", ValueRef::of_expr("c*2"), {});
    child.define("c", ValueRef::of_expr("a*3"), {});
    // (`a='c*2'` above: `c` is not defined there)
    EXPECT_TRUE(fails(child.get("a"), Kind::Recursive, "a"));
    // (a function of its name that never ends is no loop of the value)
    child.pass("w", ValueRef::of_expr("w(1)"), {});
    child.define_function("w", {"x"}, ValueRef::of_expr("w(x)"), {});
    EXPECT_TRUE(fails(child.get("w"), Kind::TooDeep, "w"));
    EXPECT_TRUE(fails(child.eval_text("w(2)"), Kind::TooDeep, "w"));
    child.pass("v", ValueRef::of_expr("v+1"), {});
    EXPECT_TRUE(gives(child.get("v"), 8));
}

// A `$` comment line and a blank line inside open parentheses are passed
// over (deck `paren_blank_call`; docs/HSPICE.md, "Choices not probed").
TEST(Eval, CommentLineInParentheses) {
    ParamScope s(ParHier::Global);
    EXPECT_TRUE(gives(s.eval_text("max(1k,\n$ c\n\n+ 3k)"), 3000));
    EXPECT_TRUE(gives(s.eval_text("max(1k, $ c\n+ 3k)"), 3000));
    EXPECT_TRUE(fails(s.eval_text("max(1k, $ c"), Kind::Syntax, "max(1k, $ c"));
}

// A result that is not finite names the first operation of finite numbers
// that gives it.
TEST(Eval, NotFiniteNamesTheOperation) {
    ParamScope s(ParHier::Global);
    s.define("big", ValueRef::of_number(1e308), {});
    EXPECT_TRUE(fails(s.eval_text("big*big/2"), Kind::NotFinite, "big*big/2", "1e308 * 1e308"));
}

// A value passed does not depend on where the evaluation started: read
// from a body name of the level, it is the value it has when read first.
TEST(Eval, ValuePassedReadFromTheBody) {
    for (bool traced : {false, true}) {
        SCOPED_TRACE(traced ? "traced" : "not traced");
        ParamScope top(ParHier::Local);
        top.define("c", ValueRef::of_number(1), {});
        top.define("k", ValueRef::of_number(2), {});
        ParamScope child = top.child();
        child.pass("a", ValueRef::of_expr("c*k"), {});
        child.define("c", ValueRef::of_expr("a*3"), {});
        Trace trace;
        // `c` first: `a` loops back to itself through `c`, so it is read
        // above (2), and `c` is 6
        EXPECT_TRUE(gives(child.get("c", traced ? &trace : nullptr), 6));
        EXPECT_TRUE(gives(child.get("a", traced ? &trace : nullptr), 2));
    }
}

// Values passed that read each other: HSPICE computes the values of an X line in
// the order of the line (decks `ring_*`), so the
// first one on the loop is read above, wherever the evaluation starts.
TEST(Eval, ValuesPassedThatReadEachOther) {
    for (const std::string start : {"a", "b", "c", "body"}) {
        for (bool in_condition : {false, true}) {
            SCOPED_TRACE(start + (in_condition ? ", in a condition" : ""));
            ParamScope top(ParHier::Local);
            top.define("a", ValueRef::of_number(1), {});
            top.define("b", ValueRef::of_number(2), {});
            top.define("c", ValueRef::of_number(3), {});
            ParamScope child = top.child();
            child.pass("b", ValueRef::of_expr("c*10"), {});
            child.pass("c", ValueRef::of_expr("body"), {});
            child.pass("a", ValueRef::of_expr("b+1"), {});
            child.define("body", ValueRef::of_expr("a*2"), {});
            auto value = [&](const std::string& name) {
                EvalResult result;
                EXPECT_TRUE(child.binding(name, in_condition, result));
                return result;
            };
            value(start);
            EXPECT_TRUE(gives(value("b"), 30)); // `c*10` above
            EXPECT_TRUE(gives(value("a"), 31));
            EXPECT_TRUE(gives(value("body"), 62));
            EXPECT_TRUE(gives(value("c"), 62));
        }
    }
}

// A value passed that leads to a loop of values after it on the line is read
// above too: HSPICE has not computed them yet (decks `ring_*` of
// tests/hspice).
TEST(Eval, ValuesPassedThatLeadToALoop) {
    struct Case {
        std::vector<std::pair<std::string, std::string>> line;
        std::vector<double> values;
    };
    const std::vector<Case> cases = {
        {{{"u", "w"}, {"w", "l"}, {"l", "w"}}, {1, 2, 2}},
        {{{"l", "w"}, {"u", "l"}, {"w", "l"}}, {1, 1, 1}},
        {{{"w", "l"}, {"l", "w"}, {"u", "w+q"}, {"q", "5"}}, {2, 2, 7, 5}},
        {{{"u", "w+q"}, {"q", "5"}, {"w", "l"}, {"l", "w"}}, {101, 5, 2, 2}},
        {{{"t", "u"}, {"u", "w"}, {"w", "l"}, {"l", "w"}}, {7, 1, 2, 2}},
        {{{"t", "u"}, {"w", "l"}, {"l", "w"}, {"u", "w"}}, {7, 2, 2, 2}},
        {{{"u", "t"}, {"w", "l"}, {"l", "t"}, {"t", "w"}}, {9, 2, 2, 2}},
        {{{"u", "w+p"}, {"w", "l"}, {"l", "w"}, {"p", "q"}, {"q", "p"}}, {201, 2, 2, 100, 100}},
        {{{"w", "l"}, {"l", "w"}, {"u", "w+p"}, {"p", "q"}, {"q", "p"}}, {2, 2, 201, 100, 100}},
        // `z` is a parameter of the body: `w*3`
        {{{"u", "z"}, {"w", "l"}, {"l", "w"}}, {70, 2, 2}},
    };
    ParamScope top(ParHier::Local);
    const std::vector<std::pair<std::string, double>> above = {
        {"w", 1}, {"l", 2}, {"u", 7}, {"t", 9}, {"q", 100}, {"p", 200}, {"z", 70}};
    for (const auto& [name, value] : above) top.define(name, ValueRef::of_number(value), {});
    for (const Case& c : cases) {
        for (std::size_t start = 0; start < c.line.size(); ++start) {
            for (bool in_condition : {false, true}) {
                std::string read;
                ParamScope child = top.child();
                child.define("z", ValueRef::of_expr("w*3"), {});
                for (const auto& [name, text] : c.line) {
                    child.pass(name, ValueRef::of_expr(text), {});
                    read += name + "=" + text + " ";
                }
                SCOPED_TRACE(read + "from " + c.line[start].first +
                             (in_condition ? " in a condition" : ""));
                EvalResult result;
                child.binding(c.line[start].first, in_condition, result);
                for (std::size_t k = 0; k < c.line.size(); ++k) {
                    ASSERT_TRUE(child.binding(c.line[k].first, in_condition, result));
                    EXPECT_TRUE(gives(result, c.values[k])) << c.line[k].first;
                }
            }
        }
    }
    // a value that has no value above
    ParamScope child = top.child();
    child.pass("w", ValueRef::of_expr("only_here"), {});
    child.pass("only_here", ValueRef::of_expr("l"), {});
    child.pass("l", ValueRef::of_expr("only_here"), {});
    EXPECT_TRUE(fails(child.get("w"), Kind::Undefined, "only_here"));
    EXPECT_TRUE(gives(child.get("l"), 2));
}

// In a condition a comparison is exact and any value but 0 is true; in a
// value a comparison has a tolerance and the truth starts at 1e-28.
TEST(Eval, Conditions) {
    ParamScope s(ParHier::Global);
    s.define("a", ValueRef::of_number(1), {});
    s.define("b", ValueRef::of_number(1 + 1e-15), {});
    s.define("t", ValueRef::of_number(1e-30), {});
    s.define("c", ValueRef::of_expr("a<b"), {});
    s.define("d", ValueRef::of_expr("t&&1"), {});
    EXPECT_TRUE(gives(s.get("c"), 0));
    EXPECT_EQ(holds(s, "c"), 1);
    EXPECT_TRUE(gives(s.get("c"), 0)); // (the two rules do not share their results)
    EXPECT_TRUE(gives(s.get("d"), 0));
    EXPECT_EQ(holds(s, "d"), 1);
    EXPECT_EQ(holds(s, "!t"), 0);
    EXPECT_EQ(holds(s, "t?1:0"), 1);
    EXPECT_TRUE(gives(s.eval_text("t?1:0"), 0));
    EXPECT_EQ(holds(s, "nope"), -1);
    // what only a simulation gives is 0 in a value and an error in a condition
    EXPECT_TRUE(gives(s.eval_text("time+1"), 1));
    EXPECT_EQ(holds(s, "time"), -1);
}

// A level that shares the statements of a subckt definition with the
// other instances of it still has its own values.
TEST(Eval, SharedStatements) {
    ParamScope top(ParHier::Local);
    int definition = 0; // (its address names the subckt)
    double widths[] = {1, 2, 3};
    for (double width : widths) {
        SCOPED_TRACE(width);
        ParamScope instance = top.child();
        if (!instance.use_shared(&definition)) {
            instance.define("twice", ValueRef::of_expr("w*2"), {});
            instance.keep_shared(&definition);
        }
        instance.pass("w", ValueRef::of_number(width), {});
        EXPECT_TRUE(gives(instance.get("twice"), 2 * width));
    }
}

// A parameter read more than 31 levels above is noted: HSPICE does not
// reach it.
TEST(Eval, FarReads) {
    ParamScope top(ParHier::Global);
    top.define("far", ValueRef::of_number(1), {});
    std::vector<ParamScope> levels;
    levels.reserve(40);
    levels.push_back(top.child());
    for (int k = 1; k < 40; ++k) levels.push_back(levels.back().child());
    EXPECT_TRUE(gives(levels[10].get("far"), 1));
    EXPECT_TRUE(top.far_reads().empty());
    EXPECT_TRUE(gives(levels[39].get("far"), 1));
    std::vector<FarRead> far = top.far_reads();
    ASSERT_EQ(far.size(), 1u);
    EXPECT_EQ(far[0].name, "far");
    EXPECT_EQ(far[0].levels, 40u);
}

// A loop names its names, in the order they read each other.
TEST(Eval, CyclesNameTheirNames) {
    ParamScope top(ParHier::Local);
    top.define("a", ValueRef::of_expr("b+1"), {});
    top.define("b", ValueRef::of_expr("c"), {});
    top.define("c", ValueRef::of_expr("2*a"), {});
    top.define("x", ValueRef::of_expr("x+1"), {});
    EXPECT_TRUE(fails(top.get("a"), Kind::Recursive, "a", "a -> b -> c -> a"));
    EXPECT_TRUE(fails(top.get("b"), Kind::Recursive, "b", "b -> c -> a -> b"));
    EXPECT_TRUE(fails(top.eval_text("1+c"), Kind::Recursive, "c", "c -> a -> b -> c"));
    EXPECT_TRUE(fails(top.get("x"), Kind::Recursive, "x", "x -> x"));
    EXPECT_EQ(top.get("x").error.message(), "parameter `x` depends on itself");
    // (a value passed is evaluated above when it loops, and the loop it met
    // is the error when that fails too)
    ParamScope child = top.child();
    child.pass("p", ValueRef::of_expr("q*2"), {});
    child.define("q", ValueRef::of_expr("p*3"), {});
    EXPECT_TRUE(fails(child.get("p"), Kind::Recursive, "p", "p -> q -> p"));
    // (a function that calls itself)
    top.define_function("f", {"n"}, ValueRef::of_expr("f(n+1)"), {});
    EvalResult deep = top.eval_text("f(1)");
    EXPECT_TRUE(fails(deep, Kind::TooDeep, "f"));
    EXPECT_EQ(deep.error.message(), "calls of the function `f` nest more than 64 deep");
}

// Whether calls nest too deeply does not depend on the names that led to them.
TEST(Eval, CallsNestAsDeeplyFromEachName) {
    for (int nested : {4, 9, 14}) {
        std::string outcomes;
        for (int names = 0; names <= 120; names += 10) {
            ParamScope top(ParHier::Local);
            const int calls = 50;
            for (int k = 0; k < calls; ++k) {
                const std::string next = "f" + std::to_string(k + 1);
                const std::string body = repeat("-(", nested) + next + "(x)" + repeat(")", nested);
                top.define_function("f" + std::to_string(k), {"x"}, ValueRef::of_expr(body), {});
            }
            top.define_function("f" + std::to_string(calls), {"x"}, ValueRef::of_expr("x"), {});
            top.define("p0", ValueRef::of_expr("f0(7)"), {});
            for (int k = 1; k <= names; ++k) {
                top.define("p" + std::to_string(k), ValueRef::of_expr("p" + std::to_string(k - 1)),
                           {});
            }
            outcomes += top.get("p" + std::to_string(names)).ok ? 'v' : 'e';
        }
        EXPECT_EQ(outcomes, std::string(outcomes.size(), outcomes[0])) << nested;
    }
}

// An `X`-line value that reads its own name reads it above the new instance
// (deck `ovr_self_local`); with no definition there, HSPICE rejects it (deck
// `ovr_self_global`), also when the subckt has a default.
TEST(Eval, OverrideThatReadsItself) {
    for (ParHier parhier : {ParHier::Local, ParHier::Global}) {
        for (bool above : {false, true}) {
            ParamScope top(parhier);
            if (above) top.define("w", ValueRef::of_number(4), {});
            ParamScope child = top.child();
            child.define("w", ValueRef::of_number(2), {});
            child.pass("w", ValueRef::of_expr("w*3"), {});
            if (above) {
                EXPECT_TRUE(gives(child.get("w"), parhier == ParHier::Local ? 12 : 4));
                continue;
            }
            EvalResult self = child.get("w");
            EXPECT_TRUE(fails(self, Kind::OverrideSelf, "w"));
            EXPECT_EQ(self.error.message(),
                      "the `X`-line value of `w` reads `w`, which no level above the new "
                      "instance defines");
            EXPECT_TRUE(fails(child.eval_text("w+1"), Kind::OverrideSelf, "w"));
        }
    }
    // (a `.param` of the subckt that reads itself with nothing above is a loop)
    ParamScope top(ParHier::Local);
    ParamScope child = top.child();
    child.define("v", ValueRef::of_expr("v*3"), {});
    EXPECT_TRUE(fails(child.get("v"), Kind::Recursive, "v", "v -> v"));
}

// A statistical function gives its nominal value through a `.param` (deck
// `stat_nominal`); HSPICE rejects it directly in an element value (decks
// `stat_direct`, `stat_in_mos`) or a card item (deck `card_stat_direct`), also in
// a branch not taken. A `.param` function of its name hides it (deck
// `stat_user_func`).
TEST(Eval, StatisticalFunctions) {
    ParamScope top(ParHier::Global);
    top.define("p", ValueRef::of_expr("agauss(1k, 0.1k, 3)"), {});
    top.define("u", ValueRef::of_expr("aunif(3k, 0.1k)"), {});
    EXPECT_TRUE(gives(top.get("p"), 1000));
    EXPECT_TRUE(gives(top.get("u"), 3000));
    EXPECT_TRUE(
        gives(top.eval_text("gauss(2k, 0.1, 3, 2) + unif(4k, 0.1, 1) + limit(1, 0.1)"), 6001));
    EXPECT_TRUE(gives(top.eval_text("p*2", Origin::Kind::Element), 2000));
    EXPECT_TRUE(gives(top.eval(ValueRef::of_expr("agauss(1, 0.1, 3)")), 1));

    EvalResult direct = top.eval(ValueRef::of_expr("2*agauss(1, 0.1, 3)"), Origin::Kind::Element);
    EXPECT_TRUE(fails(direct, Kind::Statistical, "agauss"));
    EXPECT_EQ(direct.error.message(), "`agauss` cannot be called directly in an element value or "
                                      "a model card: it belongs in a `.param`");
    EXPECT_TRUE(fails(top.eval_text("1 ? 1 : max(1, LIMIT(1, 0.1))", Origin::Kind::Card),
                      Kind::Statistical, "limit"));
    EXPECT_TRUE(gives(top.eval(ValueRef::of_number(3), Origin::Kind::Element), 3));

    // the counts of the arguments, and every argument is evaluated
    EXPECT_TRUE(gives(top.eval_text("agauss(1) + unif(1, 2, 3, 4) + limit(1, 2, 3)"), 3));
    EXPECT_TRUE(fails(top.eval_text("gauss(1, 2, 3, 4, 5)"), Kind::Arguments, "gauss"));
    EXPECT_EQ(top.eval_text("gauss(1, 2, 3, 4, 5)").error.message(),
              "`gauss` takes 0 to 4 argument(s), but 5 were given");
    EXPECT_TRUE(fails(top.eval_text("agauss(1, nope, 3)"), Kind::Undefined, "nope"));

    top.define_function("unif", {"a", "b"}, ValueRef::of_expr("(a+b)/2"), {});
    EXPECT_TRUE(gives(top.eval_text("unif(1k, 3k)", Origin::Kind::Element), 2000));
}

// The whole value of a parameter, with no quotes: HSPICE reads a call of a
// statistical function, or of a name that starts with `opt` (the parameter of
// an optimization), with a rule of its own (decks `stat_args_*` and `opt_*` of
// tests/hspice).
TEST(Eval, ValuesThatVary) {
    const auto value = [](std::string_view text, bool quoted = false) {
        ParamScope top(ParHier::Global);
        top.define("q", ValueRef::of_number(1000), {});
        top.define_function("optimum", {"a"}, ValueRef::of_expr("a*3"), {});
        top.define_function("gauss", {"a", "b"}, ValueRef::of_expr("a+b"), {});
        top.define("p", ValueRef::of_expr(text, Value::Fault::None, quoted), {});
        return top.get("p");
    };
    for (const char* text :
         {"agauss(2k,0.1,3)", "agauss(2k 0.1 3)", "AGAUSS ( 2k , 0.1 3 )", "agauss(2k -100 3)",
          "agauss('q*2' 0.1 3)", "agauss(\"q*2\",0.1,3)", "agauss(2*q,0.1,3)", "agauss(2k,,0.1,3)",
          "agauss(2k,\n+ 0.1 $ the variation\n+ 3)", "agauss(2k)", "agauss(2k,0.1)",
          "unif(2k,0.1,2,3)", "limit(2k,0.1,3)", "opt1(2k,1k,3k)", "opt1(2k 1k 3k)",
          "opt1 (2k,1k,3k,100)", "OPT('q*2','q/2','q*3')", "optical(2k,q,3k)",
          // a function of the netlist is for the expressions
          "gauss(2k,0.1)", "optimum(2k,1k,3k)"}) {
        EXPECT_TRUE(gives(value(text), 2000)) << text;
    }
    EXPECT_TRUE(gives(value("agauss(-2k,0.1,3)"), -2000));
    EXPECT_TRUE(gives(value("agauss()"), 0));
    EXPECT_TRUE(gives(value("gauss(2k,0.1)", true), 2000.1));
    EXPECT_TRUE(gives(value("optimum(2k)", true), 6000));

    EXPECT_TRUE(fails(value("agauss(2k,0.1,3,2,1)"), Kind::Arguments, "agauss"));
    EXPECT_TRUE(fails(value("opt1(2k,1k)"), Kind::Arguments, "opt1"));
    EXPECT_EQ(value("opt1(2k,1k)").error.message(),
              "`opt1` takes 3 or 4 argument(s), but 2 were given");
    EXPECT_TRUE(fails(value("opt1(2k,1k,3k,100,5)"), Kind::Arguments, "opt1"));
    EXPECT_TRUE(fails(value("optimum(3k)"), Kind::Arguments, "optimum"));
    EXPECT_TRUE(fails(value("agauss(2k,nope,3)"), Kind::Undefined, "nope"));
    EXPECT_TRUE(fails(value("opt1(2k,1k,nope)"), Kind::Undefined, "nope"));
    for (const char* text : {"agauss(2k + 1k,0.1,3)", "agauss(max(1k,2k) 0.1 3)",
                             "agauss((2k),0.1,3)", "opt1(2k,1k,3k"}) {
        EXPECT_FALSE(value(text).ok) << text;
    }
    // only as the whole value
    EXPECT_TRUE(fails(value("opt1(2k,1k,3k)", true), Kind::UnknownFunction, "opt1"));
    EXPECT_TRUE(fails(value("opt1(2k,1k,3k)*2"), Kind::UnknownFunction, "opt1"));
    EXPECT_FALSE(value("agauss(2k 0.1 3)", true).ok);
}

// A value with a fault of its text has no number: HSPICE rejects the deck.
TEST(Eval, ValuesWithAFault) {
    ParamScope top(ParHier::Global);
    struct Case {
        Value::Fault fault;
        const char* message;
    };
    const Case cases[] = {
        {Value::Fault::Braces, "the value has `{` or `}`, which HSPICE rejects"},
        {Value::Fault::DollarInQuotes, "the value has a `$` inside quotes, which HSPICE rejects"},
        {Value::Fault::LineInQuotes,
         "the value has a line inside quotes that is not a `+` line, which HSPICE rejects"},
        {Value::Fault::CommentInParens,
         "the value has a `*` comment line inside parentheses, which HSPICE rejects"},
    };
    for (const Case& c : cases) {
        EvalResult value = top.eval(ValueRef::of_expr("1+2", c.fault));
        EXPECT_TRUE(fails(value, Kind::Fault, "1+2"));
        EXPECT_EQ(value.error.fault, c.fault);
        EXPECT_EQ(value.error.message(), c.message);
    }
    top.define("p", ValueRef::of_expr("1", Value::Fault::Braces), {});
    top.define_function("f", {"x"}, ValueRef::of_expr("x", Value::Fault::DollarInQuotes), {});
    ParamScope child = top.child();
    child.pass("w", ValueRef::of_expr("2", Value::Fault::LineInQuotes), {});
    EXPECT_TRUE(fails(top.eval_text("p+1"), Kind::Fault));
    EXPECT_TRUE(fails(top.eval_text("f(1)"), Kind::Fault));
    EXPECT_TRUE(fails(child.get("w"), Kind::Fault));
}

// A trace: each definition read, where it is written and at which level,
// before what its text reads; a call with its arguments; and the notes.
TEST(Trace, StepsDepthFirst) {
    ParamScope top(ParHier::Global);
    top.define("temper", ValueRef::of_number(25), Origin{Origin::Kind::Engine});
    top.define("k", ValueRef::of_number(2), {});
    top.define_function("g", {"x"}, ValueRef::of_expr("x*k"), Origin{Origin::Kind::Function});
    top.define("s", ValueRef::of_expr("agauss(k, 1, 3) + time + asin(k)"), {});
    ParamScope child = top.child();
    child.define("w", ValueRef::of_number(5), Origin{Origin::Kind::Default});
    child.define("a", ValueRef::of_expr("w + w + g(w) + g(w) + k"), {});
    child.pass("b", ValueRef::of_expr("a*2 + s + temper"), Origin{Origin::Kind::Override});

    // (the values the levels keep do not hide a step)
    EXPECT_TRUE(gives(child.get("b"), 32 * 2 + 2 + 25));
    Trace trace;
    EXPECT_TRUE(gives(child.get("b", &trace), 91));
    EXPECT_EQ(outline(trace), (Lines{
                                  "b@1=9.1e1",
                                  " a@1=3.2e1",
                                  "  w@1=5e0",
                                  "  g@0=1e1",
                                  "   k@0=2e0",
                                  " s@0=2e0",
                                  "  nominal:agauss",
                                  "  zero:time",
                                  "  range:asin",
                                  " temper@0=2.5e1",
                              }));
    ASSERT_EQ(trace.steps.size(), 10u);
    EXPECT_EQ(trace.steps[0].origin.kind, Origin::Kind::Override);
    EXPECT_EQ(trace.steps[1].origin.kind, Origin::Kind::Param);
    EXPECT_EQ(trace.steps[2].origin.kind, Origin::Kind::Default);
    EXPECT_EQ(trace.steps[3].kind, TraceStep::Kind::Call);
    EXPECT_EQ(trace.steps[3].origin.kind, Origin::Kind::Function);
    EXPECT_EQ(trace.steps[3].args, std::vector<double>{5});
    EXPECT_EQ(trace.steps[8].args, std::vector<double>{2});
    EXPECT_EQ(trace.steps[9].origin.kind, Origin::Kind::Engine);

    // a failed read is a step with its error
    Trace failed;
    child.define("bad", ValueRef::of_expr("w + nope"), {});
    EXPECT_TRUE(fails(child.eval_text("bad", Origin::Kind::Element, &failed), Kind::Undefined));
    EXPECT_EQ(outline(failed), (Lines{"bad@1=!", " w@1=5e0"}));
    EXPECT_TRUE(fails(failed.steps[0].value, Kind::Undefined, "nope"));
}

// The trace of a value passed that is read above, because its text leads back
// to it, has the steps of that text above.
TEST(Trace, ValuePassedReadAbove) {
    ParamScope top(ParHier::Local);
    top.define("c", ValueRef::of_number(1), {});
    top.define("k", ValueRef::of_number(2), {});
    ParamScope child = top.child();
    child.pass("a", ValueRef::of_expr("c*k"), {});
    child.define("c", ValueRef::of_expr("a*3"), {});
    Trace of_a;
    EXPECT_TRUE(gives(child.get("a", &of_a), 2));
    EXPECT_EQ(outline(of_a), (Lines{"a@1=2e0", " c@0=1e0", " k@0=2e0"}));
    Trace of_c;
    EXPECT_TRUE(gives(child.get("c", &of_c), 6));
    EXPECT_EQ(outline(of_c), (Lines{"c@1=6e0", " a@1=2e0", "  c@0=1e0", "  k@0=2e0"}));
}

// A read more than kHspiceReadReach levels above is a step of the trace, after
// the step of the name.
TEST(Trace, FarReads) {
    ParamScope top(ParHier::Global);
    top.define("far", ValueRef::of_number(1), {});
    std::vector<ParamScope> levels;
    levels.reserve(40);
    levels.push_back(top.child());
    for (int k = 1; k < 40; ++k) levels.push_back(levels.back().child());
    Trace trace;
    EXPECT_TRUE(gives(levels[39].eval_text("far", Origin::Kind::Param, &trace), 1));
    EXPECT_EQ(outline(trace), (Lines{"far@0=1e0", "far:far"}));
    EXPECT_EQ(trace.steps[1].levels, 40u);
}

// A chain too long for one pass gives its steps once, those of the name asked
// for first.
TEST(Trace, LongChain) {
    ParamScope s(ParHier::Global);
    const int n = 1000;
    for (int k = 0; k < n; ++k) {
        s.define("p" + std::to_string(k), ValueRef::of_expr("p" + std::to_string(k + 1) + "+1"),
                 {});
    }
    s.define("p" + std::to_string(n), ValueRef::of_number(0), {});
    Trace trace;
    EXPECT_TRUE(gives(s.get("p0", &trace), n));
    ASSERT_EQ(trace.steps.size(), static_cast<std::size_t>(n) + 1);
    std::vector<bool> seen(static_cast<std::size_t>(n) + 1);
    for (const TraceStep& step : trace.steps) {
        std::size_t k = std::stoul(step.name.substr(1));
        EXPECT_FALSE(seen[k]);
        seen[k] = true;
        EXPECT_TRUE(gives(step.value, n - static_cast<int>(k)));
    }
    EXPECT_EQ(trace.steps[0].name, "p0");
    EXPECT_EQ(trace.steps[1].name, "p1");
    EXPECT_EQ(trace.steps[1].depth, 1u);
}

namespace {

// The value and the trace of `text`, as an element value at the level of
// the element named `element`, on a walk of a netlist.
struct TraceAt : HierarchyWalk {
    TraceAt(const Netlist& netlist, std::string_view element, std::string_view text)
        : HierarchyWalk(netlist), element_(element), text_(text) {}

    void element(const ElementLine& line) override {
        if (line.name() != element_) return;
        value = scope().eval_text(text_, Origin::Kind::Element, &trace);
    }

    std::string_view element_;
    std::string_view text_;
    EvalResult value;
    Trace trace;
};

} // namespace

// Where the definitions of a deck are written: a `.param`, a function, a
// `.subckt` default, an `X`-line value, and `temper` from `.temp`,
// `.option tnom` or the default 25.
TEST(Trace, OriginsInADeck) {
    TempFolder folder;
    auto deck_of = [&](const std::string& text) {
        return parse_deck({folder.write("deck.sp", "* test\n" + text).string()});
    };
    Deck deck = deck_of(".temp 50\n"
                        ".param p=2\n"
                        ".param f(x)='x*p'\n"
                        ".subckt cell a w=1 l='w+1'\n"
                        ".param q='l*f(1)'\n"
                        "R1 a 0 1\n"
                        ".ends\n"
                        "X1 n cell w=3\n");
    Netlist netlist = build_netlist(deck);
    TraceAt walk(netlist, "R1", "q+temper");
    walk.run("");
    EXPECT_TRUE(gives(walk.value, 58));
    EXPECT_EQ(outline(walk.trace), (Lines{
                                       "q@1=8e0",
                                       " l@1=4e0",
                                       "  w@1=3e0",
                                       " f@0=2e0",
                                       "  p@0=2e0",
                                       "temper@0=5e1",
                                   }));
    const std::vector<TraceStep>& steps = walk.trace.steps;
    ASSERT_EQ(steps.size(), 6u);
    const Origin::Kind kinds[] = {Origin::Kind::Param,    Origin::Kind::Default,
                                  Origin::Kind::Override, Origin::Kind::Function,
                                  Origin::Kind::Param,    Origin::Kind::Temp};
    const char* keys[] = {"q", "l", "w", "f", "p", "temp"};
    const char* values[] = {"l*f(1)", "w+1", "3", "x*p", "2", "50"};
    const std::uint32_t lines[] = {6, 5, 9, 4, 3, 2};
    for (std::size_t k = 0; k < steps.size(); ++k) {
        SCOPED_TRACE(k);
        const Origin& origin = steps[k].origin;
        EXPECT_EQ(origin.kind, kinds[k]);
        ASSERT_NE(origin.file, nullptr);
        EXPECT_EQ(text_of(origin.file->text, origin.key), keys[k]);
        EXPECT_EQ(text_of(origin.file->text, origin.value), values[k]);
        EXPECT_EQ(origin.value.line, lines[k]);
    }

    Deck tnom = deck_of(".option tnom=30\nR1 a 0 1\n");
    Netlist tnom_netlist = build_netlist(tnom);
    TraceAt at_tnom(tnom_netlist, "R1", "temper");
    at_tnom.run("");
    ASSERT_EQ(at_tnom.trace.steps.size(), 1u);
    EXPECT_EQ(at_tnom.trace.steps[0].origin.kind, Origin::Kind::Tnom);
    EXPECT_TRUE(gives(at_tnom.value, 30));

    Deck none = deck_of("R1 a 0 1\n");
    Netlist none_netlist = build_netlist(none);
    TraceAt at_none(none_netlist, "R1", "temper");
    at_none.run("");
    ASSERT_EQ(at_none.trace.steps.size(), 1u);
    EXPECT_EQ(at_none.trace.steps[0].origin.kind, Origin::Kind::Engine);
    EXPECT_EQ(at_none.trace.steps[0].origin.file, nullptr);
    EXPECT_TRUE(gives(at_none.value, 25));
}

TEST(NumberText, ExpPlainAndShortText) {
    // the shortest text that reads back
    EXPECT_EQ(exp_text(1e-6), "1e-6");
    EXPECT_EQ(exp_text(0.1 + 0.2), "3.0000000000000004e-1");
    EXPECT_EQ(exp_text(-2500), "-2.5e3");
    EXPECT_EQ(exp_text(0), "0e0");
    EXPECT_EQ(plain_text(4), "4");
    EXPECT_EQ(plain_text(2.5), "2.5");
    EXPECT_EQ(plain_text(-0.0), "-0");
    EXPECT_EQ(plain_text(1e-7), "0.0000001");
    EXPECT_EQ(plain_text(0.1 + 0.2), "0.30000000000000004");
    EXPECT_EQ(plain_text(1e21), "1000000000000000000000");
    EXPECT_EQ(plain_text(1.2345678901234568e20), "123456789012345680000");
    EXPECT_EQ(plain_text(-1.5e-3), "-0.0015");
    // the fewest digits that give back the number within 1e-12 (relative)
    EXPECT_EQ(short_text(1e-6), "1e-6");
    EXPECT_EQ(short_text(1.2e-4), "1.2e-4");
    EXPECT_EQ(short_text(1.1999999999999999e-4), "1.2e-4");
    EXPECT_EQ(short_text(100e-9 + 123456.0e-12), "2.23456e-7");
    EXPECT_EQ(short_text(3.14159265358979323846), "3.14159265359e0");
    EXPECT_EQ(short_text(-2.5e3), "-2.5e3");
    EXPECT_EQ(short_text(0), "0e0");
}

TEST(EvalMath, ValuesFollowThePrecedence) {
    EXPECT_EQ(val("2+3*4"), 14.0);
    // HSPICE: `**` associates to the left
    EXPECT_EQ(val("2**3**2"), 64.0);
    EXPECT_EQ(val("-2**2"), -4.0);
    EXPECT_EQ(val("10-4-3"), 3.0);
    EXPECT_EQ(val("64/4/2"), 8.0);
    EXPECT_EQ(val("2**-1"), 0.5);
    EXPECT_EQ(val("10--3"), 13.0);
    EXPECT_EQ(val("10 - - 3"), 13.0);
    EXPECT_EQ(val("10 - +3"), 7.0);
    EXPECT_EQ(val("!0 + !5"), 1.0);
    EXPECT_EQ(val("1 < 2 == 1"), 1.0);
    EXPECT_EQ(val("1 || 0 && 0"), 1.0);
    EXPECT_EQ(val("0 ? 1 : 0 ? 2 : 3"), 3.0);
    EXPECT_EQ(val("1 ? 0 ? 4 : 5 : 6"), 5.0);
    EXPECT_EQ(val("2^3"), 8.0);
    // a sign after a power takes one value: `2**-3**2` is `(2**-3)**2`
    EXPECT_EQ(val("2**-3**2"), 0.015625);
    EXPECT_EQ(val("2**-3*4"), 0.5);
    EXPECT_EQ(val("-2**-2"), -0.25);
    EXPECT_EQ(val("2**+3**2"), 64.0);
    EXPECT_EQ(val("2**-(1+2)**2"), 0.015625);
    EXPECT_EQ(val("2*-3**2"), -18.0);
}

TEST(EvalMath, AZeroBaseGivesZero) {
    // HSPICE gives 0 for every exponent of a zero base, with no error
    // (deck `ops2`)
    for (const char* text : {"0**0", "0^0", "0**-1", "0**0.5", "0**2", "(-0)**-1"}) {
        SCOPED_TRACE(text);
        EXPECT_EQ(val(text), 0.0);
    }
}

TEST(EvalMath, ADivisionByZeroIsALargeNumber) {
    // `x/0` is `x*1e28`: deck `eng_div_zero`; `0/0` is 0: `eng_zero_div_zero`
    EXPECT_EQ(val("1/z"), 1e28);
    EXPECT_EQ(val("-2/0"), -2e28);
    EXPECT_EQ(val("1/0 > 1"), 1.0);
    EXPECT_TRUE(fails(result_of("1e300/0"), Kind::NotFinite));
    EXPECT_EQ(val("z/z"), 0.0);
}

TEST(EvalMath, AValueIsTrueFrom1e28) {
    // deck `eng_tiny_true` gives 2 for `1e-30 ? 1 : 2`, 1 for
    // `1e-27 ? 1 : 2` and 0 for `1e-30 || z`
    EXPECT_EQ(val("1e-30 ? 1 : 2"), 2.0);
    EXPECT_EQ(val("1e-27 ? 1 : 2"), 1.0);
    EXPECT_EQ(val("1e-30 || z"), 0.0);
    EXPECT_EQ(val("-1e-27 ? 1 : 2"), 1.0);
    EXPECT_EQ(val("1e-28 && 1"), 1.0);
    EXPECT_EQ(val("1e-29 && 1"), 0.0);
    // `!` is true only for 0
    EXPECT_EQ(val("!1e-30"), 0.0);
}

TEST(EvalMath, ComparisonsHaveARelativeMargin) {
    // two values within a relative 1e-13 are equal, also for `<` and `>`:
    // deck `eng_lt_tol` gives 2, 2 and 1
    EXPECT_EQ(val("1 < 1+1e-14 ? 1 : 2"), 2.0);
    EXPECT_EQ(val("1+1e-14 > 1 ? 1 : 2"), 2.0);
    EXPECT_EQ(val("1 == 1+1e-14 ? 1 : 2"), 1.0);
}

TEST(EvalMath, OnlyTheSideThatIsNeededIsEvaluated) {
    EXPECT_EQ(val("1 ? 2 : 1e300*1e300"), 2.0);
    EXPECT_EQ(val("0 ? 1e300*1e300 : 3"), 3.0);
    EXPECT_EQ(val("0 && 1e300*1e300"), 0.0);
    EXPECT_EQ(val("1 || 1e300*1e300"), 1.0);
    EXPECT_EQ(val("0 || -2"), 1.0);
}

TEST(EvalMath, AValueIsAFiniteNumber) {
    for (const char* text : {"1e300*1e300", "1e300/1e-300", "10**400"}) {
        SCOPED_TRACE(text);
        EXPECT_TRUE(fails(result_of(text), Kind::NotFinite));
    }
}

TEST(EvalMath, FunctionsKeepTheSign) {
    // HSPICE: sqrt, log, log10 and db work on |x| and keep the sign of x
    EXPECT_EQ(val("sqrt(-4)"), -2.0);
    EXPECT_TRUE(close(val("log10(-100)"), -2.0));
    EXPECT_EQ(val("log(-1)"), 0.0);
    EXPECT_EQ(val("db(-10)"), -20.0);
    // pow uses the integer part of the exponent; pwr is |x|**y with the sign of x
    EXPECT_EQ(val("pow(2,3.9)"), 8.0);
    EXPECT_EQ(val("pow(-2,3)"), -8.0);
    EXPECT_TRUE(close(val("pwr(-4,0.5)"), -2.0));
    // `**` with a negative base uses the integer part of the exponent
    EXPECT_EQ(val("(-2)**2.5"), 4.0);
    EXPECT_EQ(val("int(-2.7)"), -2.0);
    EXPECT_EQ(val("sign(-3,2)"), 3.0);
    // nint rounds a half away from zero
    EXPECT_EQ(val("nint(2.5)"), 3.0);
    EXPECT_EQ(val("nint(-2.5)"), -3.0);
    EXPECT_EQ(val("floor(-2.7)"), -3.0);
    EXPECT_EQ(val("ceil(-2.2)"), -2.0);
}

TEST(EvalMath, ValuesOfHspice) {
    struct Case {
        const char* text;
        double want;
    };
    // The decks `funcs`, `funcs_neg` and `funcs_extra`: the listing
    // of HSPICE P-2019.06 prints 4 decimals
    const Case listed[] = {
        {"sqrt(4)", 2.0},           {"pow(2,3)", 8.0},         {"10+pow(-2,3)", 2.0},
        {"pow(2,0.5)", 1.0},        {"pow(2,2.7)", 4.0},       {"10+pwr(-2,2)", 6.0},
        {"10+pwr(-2,0.5)", 8.5858}, {"log(100)", 4.6052},      {"log10(100)", 2.0},
        {"exp(1)", 2.7183},         {"10+int(-2.7)", 8.0},     {"10+sgn(-3)", 9.0},
        {"10+sign(3,-1)", 7.0},     {"10+sqrt(-4)", 8.0},      {"10+log(-100)", 5.3948},
        {"10+log10(-100)", 8.0},    {"10+sin(1)", 10.8415},    {"10+cos(1)", 10.5403},
        {"10+tan(1)", 11.5574},     {"10+asin(0.5)", 10.5236}, {"10+acos(0.5)", 11.0472},
        {"10+atan(1)", 10.7854},    {"10+sinh(1)", 11.1752},   {"10+cosh(1)", 11.5431},
        {"10+tanh(1)", 10.7616},    {"10+db(10)", 30.0},
    };
    for (const Case& c : listed) {
        SCOPED_TRACE(c.text);
        EXPECT_NEAR(val(c.text), c.want, 5e-5);
    }
    // `.meas` of `.param x='f(...)'` on HSPICE P-2019.06, 11 digits
    const Case measured[] = {
        {"ln(2)", 6.9314718056e-01},
        {"trunc(2.7)", 2.0},
        {"round(2.5)", 3.0},
        {"round(-2.5)", -3.0},
        {"fmod(5,3)", 2.0},
        {"atan2(1,1)", 7.8539816340e-01},
        {"hypot(3,4)", 5.0},
        {"asinh(1)", 8.8137358702e-01},
        {"acosh(2)", 1.3169578969e+00},
        {"atanh(0.5)", 5.4930614433e-01},
    };
    for (const Case& c : measured) {
        SCOPED_TRACE(c.text);
        EXPECT_NEAR(val(c.text), c.want, 1e-10 * std::fabs(c.want));
    }
    // a statistical function gives its nominal value
    EXPECT_EQ(val("agauss(1k,0.1k,3)"), 1000.0);
    EXPECT_EQ(val("unif(1k,0.1k)"), 1000.0);
}

TEST(EvalMath, TheNumberOfArgumentsIsChecked) {
    for (const char* text : {"sqrt()", "sqrt(1,2)", "max(1)", "max(1,2,3)", "sign(1)", "nint()",
                             "floor(1,2)", "db()", "tanh(1,2)"}) {
        SCOPED_TRACE(text);
        EXPECT_TRUE(fails(result_of(text), Kind::Arguments));
    }
}

TEST(EvalMath, ExpStopsAt80) {
    // `exp(100)/1e40` and `cosh(100)/1e40` give 5.5406u and 2.7703u in deck
    // `eng_exp_large`; `exp(1000)` is 5.540e34 in deck `eng_exp_huge`
    EXPECT_NEAR(val("exp(100)/1e40"), 5.5406e-6, 5e-5 * 5.5406e-6);
    EXPECT_NEAR(val("cosh(100)/1e40"), 2.7703e-6, 5e-5 * 2.7703e-6);
    EXPECT_NEAR(val("sinh(100)/1e40"), 2.7703e-6, 5e-5 * 2.7703e-6);
    EXPECT_EQ(val("exp(-100)"), std::exp(-80.0));
    EXPECT_EQ(val("exp(1000)"), std::exp(80.0));
}

TEST(EvalMath, AsinAndAcosOutOfRangeGiveZero) {
    // `asin(2)` is 0, with the warning "Reset value of asin(  2.00) to
    // zero": decks `eng_asin_range` and `eng_acos_range`
    EXPECT_EQ(val("asin(2)"), 0.0);
    EXPECT_EQ(val("10+asin(-1.5)"), 10.0);
    EXPECT_EQ(val("acos(-2)"), 0.0);
    Trace trace;
    EXPECT_TRUE(
        gives(ParamScope(ParHier::Global).eval_text("asin(2)", Origin::Kind::Param, &trace), 0));
    bool noted = false;
    for (const TraceStep& step : trace.steps) noted |= step.kind == TraceStep::Kind::OutOfRange;
    EXPECT_TRUE(noted);
    EXPECT_TRUE(close(val("acos(-1)"), std::acos(-1.0)));
}

TEST(EvalMath, ZeroInPowLogAndDb) {
    // decks `eng_pow_zero` and `eng_pow_zero_neg`: a zero base gives 0, also
    // for a negative exponent
    for (const char* text : {"pow(z,0)", "pow(z,2)", "pwr(z,0)", "pwr(z,0.5)", "pwr(-z,0)",
                             "pow(z,-1)", "pwr(z,-1)", "pow(z,-0.5)"}) {
        SCOPED_TRACE(text);
        EXPECT_EQ(val(text), 0.0);
    }
    // `log(0)` is the logarithm of 1e-28: -64.4724 in deck `eng_log_zero`
    EXPECT_EQ(val("log(z)"), std::log(1e-28));
    EXPECT_TRUE(close(val("log10(1e-30)"), -28.0));
    EXPECT_TRUE(close(val("log10(-1e-30)"), 28.0));
    // `db(0)` is -560 in deck `eng_db_zero`
    EXPECT_TRUE(close(val("db(z)"), -560.0));
}
