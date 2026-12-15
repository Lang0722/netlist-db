// An expression of a deck as a tree, and the parser that makes it.
//
// This is the grammar that the queries read expressions with. The model
// selector has its own (`eval/expr.h`); the two differ in forms that
// HSPICE was not asked about (quotes, continuation lines, names with a
// `.`), and they are kept apart until those are measured.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace spice::query {

// The operators before a value: `-`, `+`, `!`
enum class UnOp : std::uint8_t { Neg, Plus, Not };

// The operators between two values. `Pow` is `**` or `^`.
enum class BinOp : std::uint8_t { Pow, Mul, Div, Add, Sub, Lt, Le, Gt, Ge, Eq, Ne, And, Or };

// How `op` is written (`**` for Pow)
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
    // Call: the arguments. Unary: the operand. Binary: the left and the
    // right value. Ternary: the condition, then the two values.
    std::vector<Expr> parts;
};

// Why a text is not an expression. `offset` is a byte of the text.
struct ExprError {
    std::string message;
    std::size_t offset = 0;
};

// The error as a sentence: `expected ':' at offset 4`
std::string to_string(const ExprError& error);

// Parses the expression `text`. False with `error` when it is not one.
//
// By increasing precedence: `?:` (from the right), `||`, `&&`, `== !=`,
// `< <= > >=`, `+ -`, `* /`, the signs `- + !`, `** ^`. As HSPICE does,
// `**` associates to the left (`2**3**2` is 64) and binds tighter than a
// minus before it (`-2**2` is -4), and a minus right after it takes the
// next value only (`2**-3**2` is `(2**-3)**2`).
//
// `(...)`, `{...}` and `'...'` group alike: a pair around the whole
// expression changes nothing, and a pair around a part groups that part
// (`'1'*'2'` is 2). Quotes pair in order: the first opens, the next
// closes. A name is letters, digits and `_`, in any letter case.
//
// An expression nests at most 256 deep, and its tree is at most that
// high, so that a reader of the tree needs only a small stack.
bool parse_expr(std::string_view text, Expr& out, ExprError& error);

// Whether `text` is one name and nothing else (`rval`, ` rval `, `'rval'`)
bool is_one_name(std::string_view text);

// The names of the parameters that `expr` uses, each once, in the order
// of their first use. The name of a called function is not one of them.
std::vector<std::string> free_names(const Expr& expr);

} // namespace spice::query
