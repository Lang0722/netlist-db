// Tests of the expressions of the query engine: the tests of the Rust
// crate `netlist-expr` (`expr/src/parse.rs`) that read a tree or an
// error. Those that read a value come with the evaluation.
#include <string>
#include <string_view>
#include <vector>

#include "check.h"
#include "query/expr/builtins.h"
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
    return test_result("expr tests");
}
