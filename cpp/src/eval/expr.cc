#include "eval/expr.h"

#include <cmath>
#include <utility>

#include "scan/number.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// An operator: its text, and a longer text that is not this operator (`*`
// is not the start of `**`).
struct OpToken {
    string_view text;
    string_view longer;
    Op op;
};

constexpr OpToken kOr[] = {{"||", "|||", Op::Or}};
constexpr OpToken kAnd[] = {{"&&", "&&&", Op::And}};
constexpr OpToken kEquality[] = {{"==", "===", Op::Eq}, {"!=", "!==", Op::Ne}};
constexpr OpToken kRelational[] = {
    {"<=", "<==", Op::Le}, {">=", ">==", Op::Ge}, {"<", "<=", Op::Lt}, {">", ">=", Op::Gt}};
// (`a--b` is an operator and the sign of `b`, as measured; three signs stop)
constexpr OpToken kAdditive[] = {{"+", "+++", Op::Add}, {"-", "---", Op::Sub}};
constexpr OpToken kMultiplicative[] = {{"*", "**", Op::Mul}, {"/", "//", Op::Div}};

// `text` on one line: the text of a value can hold `+` lines.
std::string on_one_line(string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c == '\r' || c == '\n') c = ' ';
    }
    return out;
}

// Whether a name can start with the character `c`, or go on with it.
bool is_raw_byte(char32_t c) { return c >= 0xF780 && c <= 0xF7FF; } // (see text/decode.h)
bool starts_name(char32_t c) { return is_alphabetic(c) || c == '_' || is_raw_byte(c); }
bool continues_name(char32_t c) {
    return is_alphanumeric(c) || c == '_' || c == '.' || c == '$' || is_raw_byte(c);
}

// A chain whose first operand is `first`
Expr chain_of(Expr first) {
    Expr all;
    all.kind = Expr::Kind::Chain;
    all.parts.reserve(2);
    all.parts.push_back(std::move(first));
    return all;
}

// A parser by recursive descent: one function for each level of
// precedence. A function fills `out`, which is empty when it is called,
// or returns false when the text is not valid, and `error_` says why.
class ExprParser {
  public:
    explicit ExprParser(string_view text) : text_(text) {}

    bool parse(Expr& out, EvalError& error) {
        if (ternary(out)) {
            skip_space();
            if (pos_ == text_.size()) return true;
            fail("unexpected `" + std::string(rest()) + "`");
        }
        error = std::move(error_);
        return false;
    }

  private:
    using Level = bool (ExprParser::*)(Expr&);

    string_view rest() const { return text_.substr(pos_); }

    bool fail(const std::string& message) {
        error_.kind = EvalError::Kind::Syntax;
        error_.name = on_one_line(trim_end(trim_start(text_)));
        error_.detail = on_one_line(message);
        return false;
    }

    // Skips white space, quotes, and the `+` of a continuation line.
    void skip_space() {
        bool line_start = false;
        for (; pos_ < text_.size(); ++pos_) {
            char c = text_[pos_];
            // (quotes only come in the arguments of a call, `agauss(0,0,'2')`)
            if (c == ' ' || c == '\t' || c == '\r' || c == '\'' || c == '"') continue;
            if (c == '\n') {
                line_start = true;
            } else if (c == '+' && line_start) {
                line_start = false;
            } else {
                break;
            }
        }
    }

    // Reads `token` (after white space) when it is next.
    bool eat(string_view token) {
        skip_space();
        if (!starts_with(rest(), token)) return false;
        pos_ += token.size();
        return true;
    }

    // Whether `token` is next, and not `longer`.
    bool next_is(string_view token, string_view longer) {
        skip_space();
        return starts_with(rest(), token) && !starts_with(rest(), longer);
    }

    // Counts one more level of nesting.
    bool nest() {
        if (++depth_ > kMaxExprNesting) return fail("expression nested too deeply");
        return true;
    }

    // `c ? a : b`
    bool ternary(Expr& out) {
        if (!nest()) return false;
        if (!logical_or(out)) return false;
        if (eat("?")) {
            Expr yes, no;
            if (!ternary(yes)) return false;
            if (!eat(":")) return fail("`?` without `:`");
            if (!ternary(no)) return false;
            Expr choice;
            choice.kind = Expr::Kind::Choice;
            choice.parts.push_back(std::move(out)); // the condition
            choice.parts.push_back(std::move(yes));
            choice.parts.push_back(std::move(no));
            out = std::move(choice);
        }
        --depth_;
        return true;
    }

    // The operator of `ops` that is next, or null.
    template <std::size_t N>
    const OpToken* next_op(const OpToken (&ops)[N]) {
        skip_space();
        string_view text = rest();
        for (const OpToken& token : ops) {
            if (starts_with(text, token.text) && !starts_with(text, token.longer)) return &token;
        }
        return nullptr;
    }

    // Operands read by `next`, with the operators `ops` between them. One
    // operand alone stays as it is: most levels of most expressions.
    template <std::size_t N>
    bool chain(const OpToken (&ops)[N], Level next, Expr& out) {
        if (!(this->*next)(out)) return false;
        bool is_chain = false;
        while (const OpToken* found = next_op(ops)) {
            pos_ += found->text.size();
            Expr operand;
            if (!(this->*next)(operand)) return false;
            if (!is_chain) out = chain_of(std::move(out));
            is_chain = true;
            out.ops.push_back(found->op);
            out.parts.push_back(std::move(operand));
        }
        return true;
    }

    bool logical_or(Expr& out) { return chain(kOr, &ExprParser::logical_and, out); }
    bool logical_and(Expr& out) { return chain(kAnd, &ExprParser::equality, out); }
    bool equality(Expr& out) { return chain(kEquality, &ExprParser::relational, out); }
    bool relational(Expr& out) { return chain(kRelational, &ExprParser::additive, out); }
    bool additive(Expr& out) { return chain(kAdditive, &ExprParser::multiplicative, out); }
    bool multiplicative(Expr& out) { return chain(kMultiplicative, &ExprParser::unary, out); }

    // The signs `-`, `+` and `!` before an operand that `operand` reads
    bool signed_operand(Level operand, Level self, Expr& out) {
        if (!nest()) return false;
        if (eat("-")) {
            if (!one_part(Expr::Kind::Negate, self, out)) return false;
        } else if (eat("+")) {
            if (!(this->*self)(out)) return false;
        } else if (next_is("!", "!=")) {
            ++pos_;
            if (!one_part(Expr::Kind::Not, self, out)) return false;
        } else if (!(this->*operand)(out)) {
            return false;
        }
        --depth_;
        return true;
    }

    bool one_part(Expr::Kind kind, Level part, Expr& out) {
        Expr inner;
        if (!(this->*part)(inner)) return false;
        out.kind = kind;
        out.parts.push_back(std::move(inner));
        return true;
    }

    bool unary(Expr& out) { return signed_operand(&ExprParser::power, &ExprParser::unary, out); }

    // `a ** b ** c`, from left to right
    bool power(Expr& out) {
        if (!primary(out)) return false;
        bool is_chain = false;
        while (eat("**") || eat("^")) {
            Expr exponent_value;
            if (!exponent(exponent_value)) return false;
            if (!is_chain) out = chain_of(std::move(out));
            is_chain = true;
            out.ops.push_back(Op::Pow);
            out.parts.push_back(std::move(exponent_value));
        }
        return true;
    }

    // The operand after `**`: its signs take that operand only.
    bool exponent(Expr& out) {
        return signed_operand(&ExprParser::primary, &ExprParser::exponent, out);
    }

    // A number, a name, a call or an expression in parentheses
    bool primary(Expr& out) {
        skip_space();
        string_view text = rest();
        if (text.empty()) return fail("missing value");
        Char first = first_char(text);
        if (first.code == '(') {
            ++pos_;
            if (!ternary(out)) return false;
            if (!eat(")")) return fail("`(` without `)`");
            return true;
        }
        if (is_ascii_digit(text.front()) || text.front() == '.') {
            ScannedNumber number;
            // (a number too large for a double is not a number)
            if (!scan_number(text, number) || !std::isfinite(number.value)) {
                return fail("bad number `" + std::string(text) + "`");
            }
            pos_ += number.len;
            out.kind = Expr::Kind::Number;
            out.number = number.value;
            return true;
        }
        if (!starts_name(first.code)) {
            return fail("unexpected `" + std::string(text.substr(0, first.len)) + "`");
        }
        std::size_t len = 0;
        while (len < text.size()) {
            Char next = first_char(text.substr(len));
            if (!continues_name(next.code)) break;
            len += next.len;
        }
        out.name.assign(text.substr(0, len));
        for (char& c : out.name) c = ascii_lower(c);
        pos_ += len;
        if (!eat("(")) {
            out.kind = Expr::Kind::Name;
            return true;
        }
        out.kind = Expr::Kind::Call;
        if (eat(")")) return true;
        for (;;) {
            Expr argument;
            if (!ternary(argument)) return false;
            out.parts.push_back(std::move(argument));
            if (eat(")")) return true;
            if (!eat(",")) return fail("bad arguments of `" + out.name + "`");
        }
    }

    string_view text_;
    std::size_t pos_ = 0;
    std::size_t depth_ = 0;
    EvalError error_;
};

} // namespace

bool parse_expr(std::string_view text, Expr& out, EvalError& error) {
    return ExprParser(text).parse(out, error);
}

bool is_constant(const Expr& expr) {
    if (expr.kind == Expr::Kind::Name || expr.kind == Expr::Kind::Call) return false;
    for (const Expr& part : expr.parts) {
        if (!is_constant(part)) return false;
    }
    return true;
}

} // namespace spice
