// Tests of the expressions of the query engine: the tests of the Rust
// crate `netlist-expr` (`expr/src/parse.rs`, `eval.rs`, `builtins.rs`).
// The values that the decks of `scripts/hspice_kit/engines` and the golden
// cases measured on HSPICE are named at their checks.
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "check.h"
#include "query/expr/builtins.h"
#include "query/expr/eval.h"
#include "query/expr/parse.h"

namespace {

using namespace spice::query;
using std::string;
using std::string_view;

// `expr` with every operation in parentheses, its operator first:
// `(+ 1 (* 2 a))`, `(f a b)`, `(?: c 1 2)`
string shown(const Expr& expr) {
    string head;
    switch (expr.kind) {
    case Expr::Kind::Num: {
        string number = std::to_string(expr.num);
        number.erase(number.find_last_not_of('0') + 1);
        if (number.back() == '.') number.pop_back();
        return number;
    }
    case Expr::Kind::Ident: return expr.name;
    case Expr::Kind::Call: head = expr.name; break;
    case Expr::Kind::Unary:
        head = expr.unary == UnOp::Neg ? "neg" : expr.unary == UnOp::Plus ? "plus" : "not";
        break;
    case Expr::Kind::Binary: head = op_text(expr.binary); break;
    case Expr::Kind::Ternary: head = "?:"; break;
    }
    string text = "(" + head;
    for (const Expr& part : expr.parts) text += " " + shown(part);
    return text + ")";
}

// The tree of `text`, or `error at N` for the byte of its error
string parsed(string_view text) {
    Expr expr;
    ExprError error;
    if (!parse_expr(text, expr, error)) return "error at " + std::to_string(error.offset);
    return shown(expr);
}

void test_precedence() {
    CHECK(parsed("2+3*4") == "(+ 2 (* 3 4))");
    // HSPICE: `**` associates to the left
    CHECK(parsed("2**3**2") == "(** (** 2 3) 2)");
    CHECK(parsed("-2**2") == "(neg (** 2 2))");
    CHECK(parsed("(1+2)*3") == "(* (+ 1 2) 3)");
    CHECK(parsed("1<2 && 3>2") == "(&& (< 1 2) (> 3 2))");
    CHECK(parsed("0||0") == "(|| 0 0)");
    CHECK(parsed("1?2:3") == "(?: 1 2 3)");
    // names are read in any letter case
    CHECK(parsed("2*WN") == "(* 2 wn)");
}

void test_associativity_and_levels() {
    CHECK(parsed("10-4-3") == "(- (- 10 4) 3)");
    CHECK(parsed("64/4/2") == "(/ (/ 64 4) 2)");
    CHECK(parsed("-2*3") == "(* (neg 2) 3)");
    CHECK(parsed("2**-1") == "(** 2 (neg 1))");
    CHECK(parsed("--3") == "(neg (neg 3))");
    CHECK(parsed("+3") == "(plus 3)");
    CHECK(parsed("!0 + !5") == "(+ (not 0) (not 5))");
    CHECK(parsed("1+2 < 4") == "(< (+ 1 2) 4)");
    CHECK(parsed("1 < 2 == 1") == "(== (< 1 2) 1)");
    CHECK(parsed("1 || 0 && 0") == "(|| 1 (&& 0 0))");
    CHECK(parsed("0 ? 1 : 0 ? 2 : 3") == "(?: 0 1 (?: 0 2 3))");
    CHECK(parsed("1 ? 0 ? 4 : 5 : 6") == "(?: 1 (?: 0 4 5) 6)");
    CHECK(parsed("2 >= 2") == "(>= 2 2)");
    CHECK(parsed("2 <= 1") == "(<= 2 1)");
    CHECK(parsed("2 != 2") == "(!= 2 2)");
    CHECK(parsed("1+1>1?5:6") == "(?: (> (+ 1 1) 1) 5 6)");
    CHECK(parsed("2*3**2") == "(* 2 (** 3 2))");
    CHECK(parsed("10+(-2)**3") == "(+ 10 (** (neg 2) 3))");
}

void test_numbers_names_and_calls() {
    CHECK(parsed("1meg") == "1000000");
    CHECK(parsed("WN") == "wn");
    CHECK(parsed("_a1") == "_a1");
    CHECK(parsed("MAX(A, 2k)") == "(max a 2000)");
    CHECK(parsed("f()") == "(f)");
    CHECK(parsed("f(g(1), 2)") == "(f (g 1) 2)");
    // white space includes tabs and the ends of lines
    CHECK(parsed(" \t1\r\n+\t2 ") == parsed("1+2"));
}

void test_quotes_and_braces_group() {
    // a pair around the whole expression changes nothing
    CHECK(parsed("'2*wn'") == parsed("2*wn"));
    CHECK(parsed("{2*wn}") == parsed("2*wn"));
    CHECK(parsed("  ' 1 + 2 '  ") == parsed("1+2"));
    // a pair around a part groups that part
    CHECK(parsed("'1'*'2'") == "(* 1 2)");
    CHECK(parsed("{1}+{2}") == "(+ 1 2)");
    CHECK(parsed("'1+2'*'3'") == "(* (+ 1 2) 3)");
    CHECK(parsed("{1+2}*3") == "(* (+ 1 2) 3)");
    CHECK(parsed("'(1+2)*{3}'") == "(* (+ 1 2) 3)");
    CHECK(parsed("max('1', {2})") == "(max 1 2)");
    // quotes pair in order, so they do not nest
    CHECK(parsed("''1''") == "error at 1");
    CHECK(parsed("'2+'") == "error at 3");
    CHECK(parsed("'1+2") == "error at 4");
    CHECK(parsed("{1+2") == "error at 4");
    CHECK(parsed("(1}") == "error at 2");
    CHECK(parsed("{1)") == "error at 2");
    CHECK(parsed("1}") == "error at 1");
    CHECK(parsed("'1'+2'") == "error at 5");
    CHECK(parsed("('1)'") == "error at 3");
}

void test_errors() {
    CHECK(parsed("2+") == "error at 2");
    CHECK(parsed("") == "error at 0");
    CHECK(parsed("''") == "error at 1");
    CHECK(parsed("(1") == "error at 2");
    CHECK(parsed("1)") == "error at 1");
    CHECK(parsed("2 3") == "error at 2");
    CHECK(parsed("1 ? 2") == "error at 5");
    CHECK(parsed("max(1,") == "error at 6");
    CHECK(parsed("max(1 2)") == "error at 6");
    CHECK(parsed("1 = 2") == "error at 2");
    CHECK(parsed("1 & 2") == "error at 2");
    CHECK(parsed("a$b") == "error at 1");
    CHECK(parsed("1 + .") == "error at 4");
    CHECK(parsed("1 + * 2") == "error at 4");

    Expr expr;
    ExprError error;
    CHECK(!parse_expr("1 ? 2", expr, error) && to_string(error) == "expected ':' at offset 5");
    CHECK(!parse_expr("(1}", expr, error) && to_string(error) == "expected ')' at offset 2");
    CHECK(!parse_expr("1}", expr, error) && to_string(error) == "unmatched '}' at offset 1");
    CHECK(!parse_expr("2 3", expr, error) && to_string(error) == "expected an operator at offset 2");
    CHECK(!parse_expr("1 + \xC3\xA9", expr, error) &&
          to_string(error) == "unexpected character '\xC3\xA9' at offset 4");
}

void test_caret_is_power() {
    CHECK(parsed("2^3") == parsed("2**3"));
    CHECK(parsed("-2^2") == parsed("-2**2"));
    CHECK(parsed("2^-3^2") == parsed("2**-3**2"));
}

void test_a_sign_after_a_power_takes_one_value() {
    // HSPICE: `2**-3**2` is `(2**-3)**2`, but `-2**2` is `-(2**2)`
    CHECK(parsed("2**-3**2") == "(** (** 2 (neg 3)) 2)");
    CHECK(parsed("2**-3*4") == "(* (** 2 (neg 3)) 4)");
    CHECK(parsed("-2**-2") == "(neg (** 2 (neg 2)))");
    CHECK(parsed("2**--3") == "(** 2 (neg (neg 3)))");
    CHECK(parsed("2**+3**2") == "(** (** 2 (plus 3)) 2)");
    CHECK(parsed("2**!0**3") == "(** (** 2 (not 0)) 3)");
    CHECK(parsed("2**-(1+2)**2") == "(** (** 2 (neg (+ 1 2))) 2)");
    // after the other operators a sign still takes a power
    CHECK(parsed("2*-3**2") == "(* 2 (neg (** 3 2)))");
    CHECK(parsed("1+-2**2") == "(+ 1 (neg (** 2 2)))");
}

// `count` times `part`, with `between` between two of them
string repeated(string_view part, std::size_t count, string_view between = "") {
    string text;
    for (std::size_t i = 0; i < count; ++i) {
        if (i != 0) text += between;
        text += part;
    }
    return text;
}

void test_deep_nesting_is_an_error() {
    Expr expr;
    ExprError error;
    CHECK(!parse_expr(repeated("(", 100000) + "1" + repeated(")", 100000), expr, error));
    CHECK(!parse_expr(repeated("1", 100000, "+"), expr, error));
    CHECK(!parse_expr(repeated("-", 100000) + "1", expr, error));

    // the deepest expressions that are read, and one level more
    std::size_t n = 255;
    string nested = repeated("(", n) + "1" + repeated(")", n);
    string chain = repeated("1", n, "+");
    CHECK(parse_expr(nested, expr, error) && shown(expr) == "1");
    CHECK(parse_expr(chain, expr, error) && free_names(expr).empty());
    CHECK(!parse_expr("(" + nested + ")", expr, error));
    CHECK(!parse_expr(chain + "+1", expr, error));
}

void test_free_names_skip_called_functions() {
    Expr expr;
    ExprError error;
    CHECK(parse_expr("f(a, B) + max(c, a) * d ? e : temper", expr, error));
    CHECK(free_names(expr) == (std::vector<string>{"a", "b", "c", "d", "e", "temper"}));
    CHECK(parse_expr("1+2", expr, error) && free_names(expr).empty());
}

void test_builtin_names() {
    CHECK(is_builtin("max") && is_builtin("MAX") && is_builtin("agauss") && is_builtin("limit"));
    CHECK(!is_builtin("f") && !is_builtin("") && !is_builtin("maxx"));
}

// An environment with fixed parameters and one function `f(x) = 10*x`.
// It records what the evaluation asked, and the name that it had no
// value for.
struct TestEnv final : Env {
    std::vector<std::pair<string, double>> vars;
    std::vector<string> calls;
    string failed;

    bool var(string_view name, double& value) override {
        calls.push_back("var:" + string(name));
        for (const auto& [known, number] : vars) {
            if (known == name) {
                value = number;
                return true;
            }
        }
        failed = string(name);
        return false;
    }

    Called user_fn(string_view name, const std::vector<double>& args, double& value) override {
        string call = "fn:" + string(name);
        for (double arg : args) {
            char text[32];
            std::snprintf(text, sizeof text, " %g", arg);
            call += text;
        }
        calls.push_back(call);
        if (name != "f" || args.size() != 1) return Called::NoFunction;
        value = 10.0 * args[0];
        return Called::Value;
    }
};

// What the evaluation of a text gave
struct Got {
    bool ok = false;
    double value = std::numeric_limits<double>::quiet_NaN();
    std::vector<Caveat> caveats;
    EvalError error;
};

Got eval_in(string_view text, Env& env) {
    Got got;
    Expr expr;
    ExprError parse_error;
    CHECK(parse_expr(text, expr, parse_error));
    got.ok = eval(expr, env, got.value, got.caveats, got.error);
    return got;
}

Got eval_with(string_view text, std::vector<std::pair<string, double>> vars) {
    TestEnv env;
    env.vars = std::move(vars);
    return eval_in(text, env);
}

// The value of `text` with no parameters; not a number when it has none
double val(string_view text) {
    Got got = eval_with(text, {});
    return got.ok ? got.value : std::numeric_limits<double>::quiet_NaN();
}

bool is_domain_error(const Got& got) { return !got.ok && got.error.kind == EvalError::Kind::Domain; }
bool is_bad_call(const Got& got) { return !got.ok && got.error.kind == EvalError::Kind::BadCall; }

// For values that pass through a decimal scale
bool close(double a, double b) {
    return a == b || std::fabs(a - b) <= 1e-12 * std::fmax(std::fabs(a), std::fabs(b));
}

Caveat statistical(string function) {
    return {Caveat::Kind::StatisticalNominal, std::move(function), 0};
}
Caveat reset(string function, double argument) {
    return {Caveat::Kind::ResetToZero, std::move(function), argument};
}
const Caveat kTemper{Caveat::Kind::Temper, "", 0};

void test_values_follow_the_precedence() {
    CHECK(val("2+3*4") == 14.0);
    CHECK(val("2**3**2") == 64.0);
    CHECK(val("-2**2") == -4.0);
    CHECK(val("(1+2)*3") == 9.0);
    CHECK(val("1<2 && 3>2") == 1.0);
    CHECK(val("0||0") == 0.0);
    CHECK(val("1?2:3") == 2.0);
    Got got = eval_with("2*WN", {{"wn", 1e-6}});
    CHECK(got.ok && close(got.value, 2e-6) && got.caveats.empty());

    CHECK(val("10-4-3") == 3.0);
    CHECK(val("64/4/2") == 8.0);
    CHECK(val("-2*3") == -6.0);
    CHECK(val("2**-1") == 0.5);
    CHECK(val("--3") == 3.0);
    CHECK(val("+3") == 3.0);
    CHECK(val("!0 + !5") == 1.0);
    CHECK(val("1+2 < 4") == 1.0);
    CHECK(val("1 < 2 == 1") == 1.0);
    CHECK(val("1 || 0 && 0") == 1.0);
    CHECK(val("0 ? 1 : 0 ? 2 : 3") == 3.0);
    CHECK(val("1 ? 0 ? 4 : 5 : 6") == 5.0);
    CHECK(val("2 >= 2") == 1.0);
    CHECK(val("2 <= 1") == 0.0);
    CHECK(val("2 != 2") == 0.0);
    CHECK(val("2 == 2.0") == 1.0);

    CHECK(val("'1+2'*'3'") == 9.0);
    CHECK(val("'(1+2)*{3}'") == 9.0);
    CHECK(val("max('1', {2})") == 2.0);

    CHECK(val("2**-3*4") == 0.5);
    CHECK(val("-2**-2") == -0.25);
    CHECK(val("2**--3") == 8.0);
    CHECK(val("2**+3**2") == 64.0);
    CHECK(val("2**!0**3") == 8.0);
    CHECK(val("2**-(1+2)**2") == 0.015625);
    CHECK(val("2*-3**2") == -18.0);
}

void test_a_param_function_is_called() {
    TestEnv env;
    Got got = eval_in("f(2) + 1", env);
    CHECK(got.ok && got.value == 21.0 && got.caveats.empty());
    CHECK(env.calls == std::vector<string>{"fn:f 2"});
    // the arguments are evaluated before the call
    TestEnv with_x;
    with_x.vars = {{"x", 3.0}};
    CHECK(eval_in("F(x*2)", with_x).value == 60.0);
    CHECK((with_x.calls == std::vector<string>{"var:x", "fn:f 6"}));
}

void test_a_param_function_hides_a_builtin() {
    // the environment is asked first; with no function there, the built-in
    TestEnv env;
    CHECK(eval_in("max(1, 2)", env).value == 2.0);
    CHECK(env.calls == std::vector<string>{"fn:max 1 2"});
    // `max(a,b) = a+b` of a deck hides the built-in (golden `func_shadow_top`)
    struct SumAsMax final : Env {
        bool var(string_view, double&) override { return false; }
        Called user_fn(string_view name, const std::vector<double>& args, double& value) override {
            if (name != "max") return Called::NoFunction;
            value = 0;
            for (double arg : args) value += arg;
            return Called::Value;
        }
    } sum;
    CHECK(eval_in("max(1, 2)", sum).value == 3.0);
    CHECK(eval_in("min(1, 2)", sum).value == 1.0);
}

void test_a_failure_of_the_environment_stops_the_evaluation() {
    // `bad` has no value, and `g(x)` has none for x < 0
    struct Failing final : Env {
        string failed;
        bool var(string_view name, double& value) override {
            if (name == "bad") {
                failed = "bad";
                return false;
            }
            value = 1.0;
            return true;
        }
        Called user_fn(string_view name, const std::vector<double>& args, double& value) override {
            if (name != "g") return Called::NoFunction;
            if (args.size() == 1 && args[0] < 0) {
                failed = "g";
                return Called::Failed;
            }
            value = 2.0;
            return Called::Value;
        }
    };
    auto failed_at = [](string_view text) {
        Failing env;
        Got got = eval_in(text, env);
        CHECK(!got.ok && got.error.kind == EvalError::Kind::Env);
        return env.failed;
    };
    // the first failure, also in the argument of a built-in or a statistical
    // function
    CHECK(failed_at("1 + agauss(bad, 1, 3)") == "bad");
    CHECK(failed_at("max(g(-1), bad)") == "g");
    CHECK(failed_at("bad / 0") == "bad");
    Failing env;
    CHECK(is_domain_error(eval_in("ok * 1e300 * 1e300", env)));
    // the side not taken is not evaluated
    Got got = eval_in("1 ? g(1) : bad", env);
    CHECK(got.ok && got.value == 2.0 && env.failed.empty());

    TestEnv plain;
    CHECK(!eval_in("1 + nope", plain).ok && plain.failed == "nope");
    CHECK(!eval_in("agauss(1, sig, 3)", plain).ok && plain.failed == "sig");
}

void test_an_unknown_function_is_a_bad_call() {
    Got got = eval_with("g(1)", {});
    CHECK(is_bad_call(got) && got.error.message == "unknown function 'g'");
}

void test_temper_is_asked_and_noted() {
    TestEnv env;
    env.vars = {{"temper", 25.0}};
    Got got = eval_in("temper + 1", env);
    CHECK(got.ok && got.value == 26.0 && got.caveats == std::vector<Caveat>{kTemper});
    CHECK(env.calls == std::vector<string>{"var:temper"});
    // one caveat, also when `temper` is written twice
    CHECK(eval_with("TEMPER*temper", {{"temper", 25.0}}).caveats == std::vector<Caveat>{kTemper});
}

void test_each_caveat_is_given_once() {
    Got got = eval_with("agauss(1,0.1,3) + gauss(2,0.1,3) + agauss(3,1,3)", {});
    CHECK(got.ok && got.value == 6.0);
    CHECK((got.caveats == std::vector<Caveat>{statistical("agauss"), statistical("gauss")}));
}

void test_a_value_is_always_a_finite_number() {
    for (string_view text : {"1e300*1e300", "1e300/1e-300", "1e999"}) {
        CHECK(is_domain_error(eval_with(text, {})));
    }
    CHECK(eval_with("10**400", {}).error.message == "10 ** 400 is not a finite number");
    CHECK(eval_with("1e999", {}).error.message == "number is out of range");
    // a value of the environment too
    const double inf = std::numeric_limits<double>::infinity();
    for (double bad : {inf, -inf, std::numeric_limits<double>::quiet_NaN()}) {
        for (string_view text : {"x", "x > 1", "x == x", "-x", "1 ? x : 0"}) {
            CHECK(is_domain_error(eval_with(text, {{"x", bad}})));
        }
    }
    CHECK(eval_with("x", {{"x", inf}}).error.message == "'x' is not a finite number");
    // and the result of a `.param` function: f(x) = 10*x
    Got got = eval_with("f(1e308)", {});
    CHECK(is_domain_error(got) && got.error.message == "f() is not a finite number");
}

void test_a_zero_base_gives_zero() {
    // HSPICE gives 0 for every exponent of a zero base, with no error
    // (golden case `ops2`)
    for (string_view text : {"0**0", "0^0", "0**-1", "0**0.5", "0**2", "(-0)**-1"}) {
        CHECK(val(text) == 0.0);
    }
}

void test_a_division_by_zero_is_a_large_number() {
    // `x/0` is `x*1e28`, with no error: deck `eng_div_zero` gives 1e28 for
    // `1/z` with `z=0`
    CHECK(eval_with("1/z", {{"z", 0.0}}).value == 1e28);
    CHECK(val("1/0") == 1e28);
    CHECK(val("-2/0") == -2e28);
    CHECK(val("1/0 > 1") == 1.0);
    CHECK(is_domain_error(eval_with("1e300/0", {})));
    // `0/0` is 0: deck `eng_zero_div_zero`
    CHECK(eval_with("z/z", {{"z", 0.0}}).value == 0.0);
}

void test_a_value_is_true_from_1e_28() {
    // deck `eng_tiny_true` gives 2 for `1e-30 ? 1 : 2`, 1 for
    // `1e-27 ? 1 : 2` and 0 for `1e-30 || z`
    CHECK(val("1e-30 ? 1 : 2") == 2.0);
    CHECK(val("1e-27 ? 1 : 2") == 1.0);
    CHECK(eval_with("1e-30 || z", {{"z", 0.0}}).value == 0.0);
    CHECK(val("-1e-27 ? 1 : 2") == 1.0);
    CHECK(val("1e-28 && 1") == 1.0);
    CHECK(val("1e-29 && 1") == 0.0);
    // `!` is true only for 0
    CHECK(val("!1e-30") == 0.0);
    CHECK(val("!0") == 1.0);
}

void test_comparisons_have_a_relative_margin() {
    // two values within a relative 1e-13 are equal, also for `<` and `>`:
    // deck `eng_lt_tol` gives 2, 2 and 1
    CHECK(val("1 < 1+1e-14 ? 1 : 2") == 2.0);
    CHECK(val("1+1e-14 > 1 ? 1 : 2") == 2.0);
    CHECK(val("1 == 1+1e-14 ? 1 : 2") == 1.0);
    CHECK(near(1.0, 1.0 + 1e-14) && !near(1e-300, 0.0) && near(0.0, 0.0));
}

void test_only_the_side_that_is_needed_is_evaluated() {
    CHECK(val("1 ? 2 : 1e300*1e300") == 2.0);
    CHECK(val("0 ? 1e300*1e300 : 3") == 3.0);
    CHECK(val("0 && 1e300*1e300") == 0.0);
    CHECK(val("1 || 1e300*1e300") == 1.0);
    CHECK(val("2 && 3") == 1.0);
    CHECK(val("0 || -2") == 1.0);
}

void test_builtins() {
    CHECK(val("sqrt(4)") == 2.0);
    CHECK(val("pow(2,3)") == 8.0);
    CHECK(val("pwr(-2,2)") == -4.0);
    CHECK(close(eval_with("log(e)", {{"e", std::exp(1.0)}}).value, 1.0));
    CHECK(close(val("log10(100)"), 2.0));
    CHECK(val("exp(0)") == 1.0);
    CHECK(val("abs(-1)") == 1.0);
    CHECK(val("min(1,2)") == 1.0);
    CHECK(val("max(1,2)") == 2.0);
    CHECK(val("int(2.7)") == 2.0);
    CHECK(val("sgn(-3)") == -1.0);
    CHECK(val("sign(3,-1)") == -3.0);
    // a statistical function gives its nominal value
    for (string function : {"agauss", "gauss"}) {
        Got got = eval_with(function + "(1k,0.1k,3)", {});
        CHECK(got.value == 1000.0 && got.caveats == std::vector<Caveat>{statistical(function)});
    }
    for (string function : {"aunif", "unif"}) {
        Got got = eval_with(function + "(1k,0.1k)", {});
        CHECK(got.value == 1000.0 && got.caveats == std::vector<Caveat>{statistical(function)});
    }
    Got four = eval_with("agauss(1k,0.1k,3,2)", {});
    CHECK(four.value == 1000.0 && four.caveats.size() == 1);
    Got limit = eval_with("limit(1,0.1)", {});
    CHECK(limit.value == 1.0 && limit.caveats == std::vector<Caveat>{statistical("limit")});
}

void test_builtins_keep_the_sign() {
    // HSPICE: sqrt, log, log10 and db work on |x| and keep the sign of x
    CHECK(val("sqrt(-4)") == -2.0);
    CHECK(close(val("log10(-100)"), -2.0));
    CHECK(val("log(-1)") == 0.0);
    CHECK(val("db(10)") == 20.0);
    CHECK(val("db(-10)") == -20.0);
    CHECK(close(val("db(0.1)"), -20.0));
    // pow uses the integer part of the exponent
    CHECK(val("pow(2,3.9)") == 8.0);
    CHECK(val("pow(-2,3)") == -8.0);
    // pwr: |x|**y with the sign of x
    CHECK(close(val("pwr(-4,0.5)"), -2.0));
    CHECK(val("pwr(4,0.5)") == 2.0);
    // `**` with a negative base uses the integer part of the exponent
    CHECK(val("(-2)**2.5") == 4.0);
    CHECK(close(val("4**0.5"), 2.0));
    CHECK(val("int(-2.7)") == -2.0);
    CHECK(val("sgn(0)") == 0.0);
    CHECK(val("sgn(5)") == 1.0);
    CHECK(val("sign(-3,2)") == 3.0);
    CHECK(val("ABS(-1)") == 1.0);
    // nint rounds a half away from zero
    CHECK(val("nint(2.5)") == 3.0);
    CHECK(val("nint(-2.5)") == -3.0);
    CHECK(val("nint(2.4)") == 2.0);
    CHECK(val("floor(2.7)") == 2.0);
    CHECK(val("floor(-2.7)") == -3.0);
    CHECK(val("ceil(2.2)") == 3.0);
    CHECK(val("ceil(-2.2)") == -2.0);
    CHECK(close(val("COSH(0)"), 1.0));
}

void test_builtin_values_of_hspice() {
    struct Case {
        string_view text;
        double want;
    };
    // The golden cases `funcs`, `funcs_neg` and `funcs_extra`: the listing
    // of HSPICE P-2019.06 prints 4 decimals
    const Case listed[] = {
        {"sqrt(4)", 2.0},          {"pow(2,3)", 8.0},         {"10+pow(-2,3)", 2.0},
        {"pow(2,0.5)", 1.0},       {"pow(2,2.7)", 4.0},       {"10+pwr(-2,2)", 6.0},
        {"10+pwr(-2,0.5)", 8.5858}, {"log(100)", 4.6052},     {"log10(100)", 2.0},
        {"exp(1)", 2.7183},        {"10+int(-2.7)", 8.0},     {"10+sgn(-3)", 9.0},
        {"10+sign(3,-1)", 7.0},    {"10+sqrt(-4)", 8.0},      {"10+log(-100)", 5.3948},
        {"10+log10(-100)", 8.0},   {"10+sin(1)", 10.8415},    {"10+cos(1)", 10.5403},
        {"10+tan(1)", 11.5574},    {"10+asin(0.5)", 10.5236}, {"10+acos(0.5)", 11.0472},
        {"10+atan(1)", 10.7854},   {"10+sinh(1)", 11.1752},   {"10+cosh(1)", 11.5431},
        {"10+tanh(1)", 10.7616},   {"10+db(10)", 30.0},
    };
    for (const Case& c : listed) CHECK(std::fabs(val(c.text) - c.want) <= 5e-5);
    // `.meas` of `.param x='f(...)'` on HSPICE P-2019.06, 11 digits
    const Case measured[] = {
        {"ln(2)", 6.9314718056e-01},      {"trunc(2.7)", 2.0},
        {"round(2.5)", 3.0},              {"round(-2.5)", -3.0},
        {"fmod(5,3)", 2.0},               {"atan2(1,1)", 7.8539816340e-01},
        {"hypot(3,4)", 5.0},              {"asinh(1)", 8.8137358702e-01},
        {"acosh(2)", 1.3169578969e+00},   {"atanh(0.5)", 5.4930614433e-01},
    };
    for (const Case& c : measured) CHECK(std::fabs(val(c.text) - c.want) <= 1e-10 * std::fabs(c.want));
}

void test_the_number_of_arguments_is_checked() {
    for (string_view text : {"sqrt()", "sqrt(1,2)", "max(1)", "max(1,2,3)", "agauss(1,2)", "unif(1)",
                             "sign(1)", "nint()", "floor(1,2)", "db()", "tanh(1,2)"}) {
        CHECK(is_bad_call(eval_with(text, {})));
    }
    CHECK(eval_with("max(1)", {}).error.message == "max() takes 2 arguments, got 1");
    CHECK(eval_with("agauss(1,2)", {}).error.message == "agauss() takes 3 to 4 arguments, got 2");
}

void test_exp_stops_at_80() {
    // `exp(100)/1e40` and `cosh(100)/1e40` give 5.5406u and 2.7703u in deck
    // `eng_exp_large`; `exp(1000)` is 5.540e34 in deck `eng_exp_huge`
    auto about = [](string_view text, double want) {
        return std::fabs(val(text) - want) <= 5e-5 * want;
    };
    CHECK(about("exp(100)/1e40", 5.5406e-6));
    CHECK(about("cosh(100)/1e40", 2.7703e-6));
    CHECK(about("sinh(100)/1e40", 2.7703e-6));
    CHECK(val("exp(100)") == std::exp(80.0));
    CHECK(val("exp(-100)") == std::exp(-80.0));
    CHECK(val("exp(1000)") == std::exp(80.0));
    CHECK(close(val("exp(1)"), std::exp(1.0)));
}

void test_asin_and_acos_out_of_range_give_zero() {
    // `asin(2)` is 0, with the warning "Reset value of asin(  2.00) to
    // zero": decks `eng_asin_range` and `eng_acos_range`
    Got got = eval_with("asin(2)", {});
    CHECK(got.ok && got.value == 0.0 && got.caveats == std::vector<Caveat>{reset("asin", 2.0)});
    got = eval_with("10+asin(-1.5)", {});
    CHECK(got.value == 10.0 && got.caveats == std::vector<Caveat>{reset("asin", -1.5)});
    got = eval_with("acos(-2)", {});
    CHECK(got.value == 0.0 && got.caveats == std::vector<Caveat>{reset("acos", -2.0)});
    // in the range: the value, with no caveat
    const double pi = std::acos(-1.0);
    got = eval_with("asin(1)", {});
    CHECK(close(got.value, pi / 2) && got.caveats.empty());
    got = eval_with("acos(-1)", {});
    CHECK(close(got.value, pi) && got.caveats.empty());
}

void test_zero_in_pow_log_and_db() {
    // decks `eng_pow_zero` and `eng_pow_zero_neg`: a zero base gives 0, also
    // for a negative exponent
    for (string_view text : {"pow(z,0)", "pow(z,2)", "pwr(z,0)", "pwr(z,0.5)", "pwr(-z,0)",
                             "pow(z,-1)", "pwr(z,-1)", "pow(z,-0.5)"}) {
        CHECK(eval_with(text, {{"z", 0.0}}).value == 0.0);
    }
    // `log(0)` is the logarithm of 1e-28: -64.4724 in deck `eng_log_zero`
    CHECK(eval_with("log(z)", {{"z", 0.0}}).value == std::log(1e-28));
    CHECK(val("ln(0)") == std::log(1e-28));
    CHECK(close(val("log10(0)"), -28.0));
    CHECK(close(val("log10(1e-30)"), -28.0));
    CHECK(close(val("log10(-1e-30)"), 28.0));
    // `db(0)` is -560 in deck `eng_db_zero`
    CHECK(close(eval_with("db(z)", {{"z", 0.0}}).value, -560.0));
}


} // namespace

int main() {
    test_precedence();
    test_associativity_and_levels();
    test_numbers_names_and_calls();
    test_quotes_and_braces_group();
    test_errors();
    test_caret_is_power();
    test_a_sign_after_a_power_takes_one_value();
    test_deep_nesting_is_an_error();
    test_free_names_skip_called_functions();
    test_builtin_names();
    test_values_follow_the_precedence();
    test_a_param_function_is_called();
    test_a_param_function_hides_a_builtin();
    test_a_failure_of_the_environment_stops_the_evaluation();
    test_an_unknown_function_is_a_bad_call();
    test_temper_is_asked_and_noted();
    test_each_caveat_is_given_once();
    test_a_value_is_always_a_finite_number();
    test_a_zero_base_gives_zero();
    test_a_division_by_zero_is_a_large_number();
    test_a_value_is_true_from_1e_28();
    test_comparisons_have_a_relative_margin();
    test_only_the_side_that_is_needed_is_evaluated();
    test_builtins();
    test_builtins_keep_the_sign();
    test_builtin_values_of_hspice();
    test_the_number_of_arguments_is_checked();
    test_exp_stops_at_80();
    test_asin_and_acos_out_of_range_give_zero();
    test_zero_in_pow_log_and_db();
    return test_result("expr tests");
}
