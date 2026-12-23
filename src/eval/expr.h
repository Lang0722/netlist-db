// An expression as a tree, and the parser that makes it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "eval/math.h"
#include "spice/eval.h"

namespace spice {

// How deeply an expression nests (`?:`, signs, powers, parentheses). A run
// of `+`, `*`, ... is a chain, not a nesting.
constexpr std::size_t kMaxExprNesting = 100;

struct Expr {
    enum class Kind : std::uint8_t {
        Number,
        Name,   // a parameter
        Negate, // `-a`
        Not,    // `!a`
        Chain,  // operators of one precedence, from left to right: `a + b - c`
        Choice, // `c ? a : b`
        Call,   // `f(a, b)`
        Varied, // the same, the whole value of a parameter: `agauss(1k 10 3)`
        Output, // a result of the simulation: `v(a,b)`, `i(v1)`
    };
    Kind kind = Kind::Number;
    double number = 0; // Number
    // In lower case. Output: all of it, its nodes as written but for white space
    std::string name;
    // Negate, Not: the operand. Chain: the operands. Choice: the condition,
    // then the two values. Call, Varied: the arguments.
    std::vector<Expr> parts;
    // Chain: `ops[k]` stands between `parts[k]` and `parts[k + 1]`. A long
    // chain is a long list, not a deep tree.
    std::vector<Op> ops;
};

// Parses `text`; false with `error` when it is not valid.
//
// By increasing precedence: `?:`, `||`, `&&`, `== !=`, `< <= > >=`, `+ -`,
// `* /`, the signs `- + !`, `** ^`. The power rules (left to right, `-2**2`
// is -4, `2**-3**2` is `(2**-3)**2`) are in golden/NOTES.md, "Numbers, units
// and operators". An operand has one sign at most: `a--b` is an operator and
// the sign of `b`, and `--b` is an error. Quotes and the `+` of a
// continuation line are white space (`'1+2'*'3'` is 7). A name is letters,
// digits and `_.$`.
//
// `can_vary`: `text` is the value of a parameter, with no quotes. When the
// whole of it is a call of a function whose value varies (scan/values.h), it is
// an Expr::Kind::Varied. HSPICE reads its arguments with a rule of its own:
// blanks and commas between them, each a number, a name or a formula with no
// blanks, or a text in quotes (decks `stat_args_*` of
// scripts/hspice_kit/choices).
bool parse_expr(std::string_view text, Expr& out, EvalError& error, bool can_vary = false);

// A text that `parse_expr` reads as `expr`, with every digit of its numbers
std::string expr_text(const Expr& expr);
// `*`
std::string_view op_text(Op op);

} // namespace spice
