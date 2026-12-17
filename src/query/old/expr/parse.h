// The expression tree and parser of the queries. The model selector has its
// own (`eval/expr.h`): they differ in forms not measured on HSPICE (quotes,
// continuation lines, names with a `.`).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace spice::query::old {

// `-`, `+`, `!`
enum class UnOp : std::uint8_t { Neg, Plus, Not };

// `Pow` is `**` or `^`.
enum class BinOp : std::uint8_t { Pow, Mul, Div, Add, Sub, Lt, Le, Gt, Ge, Eq, Ne, And, Or };

// `**` for Pow
std::string_view op_text(BinOp op);

struct Expr {
    enum class Kind : std::uint8_t {
        Num,
        Ident,   // a parameter
        Call,    // `f(a, b)`
        Unary,   // `-a`
        Binary,  // `a + b`
        Ternary, // `c ? a : b`
    };
    Kind kind = Kind::Num;
    UnOp unary = UnOp::Neg;    // Unary
    BinOp binary = BinOp::Add; // Binary
    double num = 0;            // Num
    std::string name;          // Ident, Call: in ASCII lower case
    // Call: the arguments; Unary: the operand; Binary: left, right;
    // Ternary: condition, then the two values
    std::vector<Expr> parts;
};

struct ExprError {
    std::string message;
    std::size_t offset = 0; // a byte of the text
};

// `expected ':' at offset 4`
std::string to_string(const ExprError& error);

// By increasing precedence: `?:` (from the right), `||`, `&&`, `== !=`,
// `< <= > >=`, `+ -`, `* /`, the signs `- + !`, `** ^`. `**` is left
// associative and tighter than a minus before it; a minus right after it takes
// the next value only (`2**-3**2` is `(2**-3)**2`). Measured rules:
// golden/NOTES.md, "Numbers, units and operators".
// `(...)`, `{...}` and `'...'` group alike (`'1'*'2'` is 2); quotes pair in
// order. A name is letters, digits and `_`.
// Nesting and tree height stay at most 256, so readers need only a small stack.
bool parse_expr(std::string_view text, Expr& out, ExprError& error);

// Whether `text` is one name and nothing else (`rval`, ` rval `, `'rval'`)
bool is_one_name(std::string_view text);

// The parameters `expr` uses, each once, in order of first use (not the
// called functions)
std::vector<std::string> free_names(const Expr& expr);

} // namespace spice::query::old
