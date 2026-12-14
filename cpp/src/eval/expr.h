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
    };
    Kind kind = Kind::Number;
    double number = 0; // Number
    std::string name;  // Name, Call: in lower case
    // Negate, Not: the operand. Chain: the operands. Choice: the condition,
    // then the two values. Call: the arguments.
    std::vector<Expr> parts;
    // Chain: `ops[k]` stands between `parts[k]` and `parts[k + 1]`. A long
    // chain is a long list, not a deep tree.
    std::vector<Op> ops;
};

// Parses the expression `text`. False with `error` when it is not valid.
//
// The grammar, by increasing precedence: `?:`, `||`, `&&`, `== !=`,
// `< <= > >=`, `+ -`, `* /`, the signs `- + !`, `** ^`. As in HSPICE, `**`
// and `^` associate to the left (`2**3**2` is 64) and bind tighter than a
// minus before them (`-2**2` is -4); a minus right after them takes the
// next operand only (`2**-3**2` is `(2**-3)**2`). `a--b` is an operator and
// the sign of `b`; three signs are an error.
//
// Quotes are white space (`'1+2'*'3'` is 7), and so is the `+` that starts
// a continuation line. A name is letters, digits and `_.$`.
bool parse_expr(std::string_view text, Expr& out, EvalError& error);

// Whether `expr` reads no parameter and calls no function: its value is
// the same everywhere.
bool is_constant(const Expr& expr);

} // namespace spice
