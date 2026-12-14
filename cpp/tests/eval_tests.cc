// Tests of the evaluator on its own: the limits of an expression, the
// levels of parameters, and the numbers as the tools print them.
//
// The arithmetic and the rules of whole decks are tested by the outputs of
// the tools (see tests/decks/, expected.py and parity.py), not here.
#include <string>
#include <vector>

#include "check.h"
#include "spice/eval.h"
#include "spice/levels.h"
#include "text/number_text.h"

namespace {

using namespace spice;
using Kind = EvalError::Kind;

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

// The result of a condition: 1 when it holds, 0 when not, -1 on an error.
int holds(const ParamScope& scope, const std::string& text) {
    bool holds = false;
    EvalError error;
    if (!scope.condition(text, holds, error)) return -1;
    return holds ? 1 : 0;
}

// A long expression must not end the process: its length is not a depth.
void test_long_chains_of_operators() {
    ParamScope s(ParHier::Global);
    const int n = 200000;
    CHECK(gives(s.eval_text("1" + repeat("+1", n)), n + 1));
    CHECK(gives(s.eval_text("1" + repeat("*1", n)), 1));
    CHECK(gives(s.eval_text("2" + repeat("**1", n)), 2));
    CHECK(gives(s.eval_text("1" + repeat("&&1", n)), 1));
    // (left to right)
    CHECK(gives(s.eval_text("10-3-2"), 5));
    CHECK(gives(s.eval_text("8/2/2"), 2));
    // (the right side of `&&` and `||` is not read when the left decides)
    CHECK(gives(s.eval_text("0&&nope&&nope"), 0));
    CHECK(gives(s.eval_text("1||nope||nope"), 1));
    CHECK(fails(s.eval_text("1&&0||nope"), Kind::Undefined, "nope"));
}

// An expression nested too deep is an error, and a long chain of
// parameters has a value.
void test_depth_limits() {
    ParamScope s(ParHier::Global);
    CHECK(fails(s.eval_text(repeat("-", 100000) + "1"), Kind::Syntax));
    CHECK(fails(s.eval_text(repeat("(", 100000) + "1" + repeat(")", 100000)), Kind::Syntax));
    CHECK(gives(s.eval_text("--1"), 1));
    for (int k = 0; k < 10000; ++k) {
        std::string value = "p" + std::to_string(k + 1) + "+1";
        s.define("p" + std::to_string(k), ValueRef::of_expr(value));
    }
    s.set("p10000", EvalResult::of(0));
    CHECK(gives(s.get("p0"), 10000));
    CHECK(gives(s.get("p9950"), 50));
}

void test_errors() {
    ParamScope s(ParHier::Global);
    s.define("a", ValueRef::of_expr("q+1"));
    s.define("x", ValueRef::of_expr("y"));
    s.define("y", ValueRef::of_expr("x"));
    CHECK(fails(s.get("a"), Kind::Undefined, "q"));
    CHECK(fails(s.get("x"), Kind::Recursive, "x"));
    CHECK(fails(s.get("nope"), Kind::Undefined, "nope"));
    CHECK(fails(s.eval_text("2*"), Kind::Syntax));
    CHECK(fails(s.eval_text("(1"), Kind::Syntax));
    CHECK(fails(s.eval_text("1 2"), Kind::Syntax));
    CHECK(fails(s.eval_text("f(1)"), Kind::UnknownFunction, "f"));
    CHECK(fails(s.eval_text("max(1,2,3)"), Kind::Arguments, "max"));
    CHECK(fails(s.eval_text("v(out)"), Kind::NotStatic));
    CHECK(s.get("a").error.message() == "undefined parameter `q`");
    CHECK(s.get("x").error.message() == "parameter `x` depends on itself");
}

// Names are read without their case; a function of the user hides a
// built-in one.
void test_names_and_functions() {
    ParamScope s(ParHier::Global);
    s.define("Wn", ValueRef::of_number(2));
    s.define("area(w, l)", ValueRef::of_expr("w*l"));
    s.define_function("max", {"a", "b"}, "a+b");
    CHECK(s.defines("WN") && !s.defines("area"));
    CHECK(gives(s.get("wN"), 2));
    CHECK(gives(s.eval_text("AREA(wn, 3)"), 6));
    CHECK(gives(s.eval_text("max(1, 2)"), 3));
    CHECK(gives(s.eval_text("min(1, 2)"), 1));
    CHECK(gives(s.eval(ValueRef::of_number(7)), 7));
    CHECK(gives(s.eval(ValueRef::of_expr("wn+1")), 3));
}

// Which definition of a name a level reads: the value on the X line, then
// the `.param` of the subckt, then its default; with `parhier=global`, the
// levels above come first.
void test_parhier() {
    for (ParHier parhier : {ParHier::Local, ParHier::Global}) {
        bool local = parhier == ParHier::Local;
        ParamScope top(parhier);
        top.define("w", ValueRef::of_number(1));
        top.define("only_top", ValueRef::of_number(5));

        ParamScope child = top.child();
        child.define("w", ValueRef::of_number(2));
        child.define("l", ValueRef::of_number(3));
        child.define("sum", ValueRef::of_expr("w+l"));
        CHECK(gives(child.get("w"), local ? 2 : 1));
        CHECK(gives(child.get("sum"), local ? 5 : 4));
        CHECK(gives(child.get("only_top"), 5));
        CHECK(gives(top.get("w"), 1));
        CHECK(fails(top.get("l"), Kind::Undefined, "l"));

        // a value on the X line hides the `.param` of the subckt, and its
        // text reads the names as the level of the subckt does
        child.pass("l", ValueRef::of_expr("w*10"));
        CHECK(gives(child.get("l"), local ? 20 : 10));
        CHECK(gives(child.get("sum"), local ? 22 : 11));
    }
}

// A value passed that leads back to itself is read as a whole at the
// level above, and a text that reads its own name reads it above.
void test_loops_of_a_value_passed() {
    ParamScope top(ParHier::Local);
    top.set("v", EvalResult::of(7));
    top.define("w(x)", ValueRef::of_expr("x"));
    ParamScope child = top.child();
    child.pass("a", ValueRef::of_expr("c*2"));
    child.define("c", ValueRef::of_expr("a*3"));
    // (`a='c*2'` above: `c` is not defined there)
    CHECK(fails(child.get("a"), Kind::Recursive, "a"));
    child.pass("b", ValueRef::of_expr("v"));
    EvalError loop;
    loop.kind = Kind::Recursive;
    loop.name = "b";
    child.set("v", EvalResult::failed(loop));
    CHECK(gives(child.get("b"), 7));
    CHECK(fails(child.get("v"), Kind::Recursive, "b"));
    child.pass("w", ValueRef::of_expr("w(1)"));
    child.define("w(x)", ValueRef::of_expr("w(x)"));
    CHECK(gives(child.get("w"), 1));
    CHECK(fails(child.eval_text("w(2)"), Kind::Recursive, "w"));
    child.pass("v", ValueRef::of_expr("v+1"));
    CHECK(gives(child.get("v"), 8));
}

// In a condition a comparison is exact and any value but 0 is true; in a
// value a comparison has a tolerance and the truth starts at 1e-28.
void test_conditions() {
    ParamScope s(ParHier::Global);
    s.define("a", ValueRef::of_number(1));
    s.define("b", ValueRef::of_number(1 + 1e-15));
    s.define("t", ValueRef::of_number(1e-30));
    s.define("c", ValueRef::of_expr("a<b"));
    s.define("d", ValueRef::of_expr("t&&1"));
    CHECK(gives(s.get("c"), 0));
    CHECK(holds(s, "c") == 1);
    CHECK(gives(s.get("c"), 0)); // (the two rules do not share their results)
    CHECK(gives(s.get("d"), 0));
    CHECK(holds(s, "d") == 1);
    CHECK(holds(s, "!t") == 0);
    CHECK(holds(s, "t?1:0") == 1);
    CHECK(gives(s.eval_text("t?1:0"), 0));
    CHECK(holds(s, "nope") == -1);
    // what only a simulation gives is 0 in a value and an error in a condition
    CHECK(gives(s.eval_text("time+1"), 1));
    CHECK(holds(s, "time") == -1);
}

// A level that shares the statements of a subckt definition with the
// other instances of it still has its own values.
void test_shared_statements() {
    ParamScope top(ParHier::Local);
    int definition = 0; // (its address names the subckt)
    double widths[] = {1, 2, 3};
    for (double width : widths) {
        ParamScope instance = top.child();
        if (!instance.use_shared(&definition)) {
            instance.define("twice", ValueRef::of_expr("w*2"));
            instance.keep_shared(&definition);
        }
        instance.pass("w", ValueRef::of_number(width));
        CHECK(gives(instance.get("twice"), 2 * width));
    }
}

// A parameter read more than 31 levels above is noted: HSPICE does not
// reach it.
void test_far_reads() {
    ParamScope top(ParHier::Global);
    top.define("far", ValueRef::of_number(1));
    std::vector<ParamScope> levels;
    levels.reserve(40);
    levels.push_back(top.child());
    for (int k = 1; k < 40; ++k) levels.push_back(levels.back().child());
    CHECK(gives(levels[10].get("far"), 1));
    CHECK(top.far_reads().empty());
    CHECK(gives(levels[39].get("far"), 1));
    std::vector<FarRead> far = top.far_reads();
    CHECK(far.size() == 1 && far[0].name == "far" && far[0].levels == 40);
}

void test_first_temp() {
    // (the text after the `.temp`)
    CHECK(first_temp(" 85 125") == "85");
    CHECK(first_temp(" = '2*10' 30") == "'2*10'");
    CHECK(first_temp(" 50,75") == "50");
    CHECK(first_temp(" 50$room") == "50");
    CHECK(first_temp(" t$1 2") == "t$1");
    CHECK(first_temp("") == "");
}

void test_number_text() {
    // as Rust's `{:e}` and `{}`: the shortest text that reads back
    CHECK(exp_text(1e-6) == "1e-6");
    CHECK(exp_text(0.1 + 0.2) == "3.0000000000000004e-1");
    CHECK(exp_text(-2500) == "-2.5e3");
    CHECK(exp_text(0) == "0e0");
    CHECK(plain_text(4) == "4");
    CHECK(plain_text(2.5) == "2.5");
    CHECK(plain_text(-0.0) == "-0");
    CHECK(plain_text(1e-7) == "0.0000001");
    CHECK(plain_text(0.1 + 0.2) == "0.30000000000000004");
    CHECK(plain_text(1e21) == "1000000000000000000000");
    CHECK(plain_text(1.2345678901234568e20) == "123456789012345680000");
    CHECK(plain_text(-1.5e-3) == "-0.0015");
    // the fewest digits that give back the number within 1e-12 (relative)
    CHECK(short_text(1e-6) == "1e-6");
    CHECK(short_text(1.2e-4) == "1.2e-4");
    CHECK(short_text(1.1999999999999999e-4) == "1.2e-4");
    CHECK(short_text(100e-9 + 123456.0e-12) == "2.23456e-7");
    CHECK(short_text(3.14159265358979323846) == "3.14159265359e0");
    CHECK(short_text(-2.5e3) == "-2.5e3");
    CHECK(short_text(0) == "0e0");
}

} // namespace

int main() {
    test_long_chains_of_operators();
    test_depth_limits();
    test_errors();
    test_names_and_functions();
    test_parhier();
    test_loops_of_a_value_passed();
    test_conditions();
    test_shared_statements();
    test_far_reads();
    test_first_temp();
    test_number_text();
    return test_result("evaluator tests");
}
