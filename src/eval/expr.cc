#include "eval/expr.h"

#include <cmath>
#include <utility>

#include "scan/number.h"
#include "scan/values.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace spice {

namespace {

using std::string_view;

// An operator between two operands, but for `**`, which `power` reads
struct BinaryOp {
    string_view text;
    Op op;
    int precedence;
};

// (`<=` is before `<`)
constexpr BinaryOp kBinaryOps[] = {
    {"||", Op::Or, 1}, {"&&", Op::And, 2}, {"==", Op::Eq, 3}, {"!=", Op::Ne, 3},
    {"<=", Op::Le, 4}, {">=", Op::Ge, 4},  {"<", Op::Lt, 4},  {">", Op::Gt, 4},
    {"+", Op::Add, 5}, {"-", Op::Sub, 5},  {"*", Op::Mul, 6}, {"/", Op::Div, 6},
};

// `text` on one line: the text of a value can hold `+` lines.
std::string on_one_line(string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c == '\r' || c == '\n') c = ' ';
    }
    return out;
}

// Whether a name can start with the character `c`, or go on with it.
bool starts_name(char32_t c) { return is_alphabetic(c) || c == '_' || is_raw_byte(c); }
bool continues_name(char32_t c) {
    return is_alphanumeric(c) || c == '_' || c == '.' || c == '$' || is_raw_byte(c);
}

// Makes `operand` the first operand of a chain.
void start_chain(Expr& operand) {
    Expr first = std::move(operand);
    operand = Expr();
    operand.kind = Expr::Kind::Chain;
    operand.parts.reserve(2);
    operand.parts.push_back(std::move(first));
}

// Recursive descent. Each function fills an empty `out`, or returns false with
// `error_`.
class ExprParser {
  public:
    explicit ExprParser(string_view text) : text_(text) {}

    // `is_varied`: the text is a call of a function whose value varies
    bool parse(bool is_varied, Expr& out, EvalError& error) {
        if (is_varied ? varied(out) : whole(out)) return true;
        error = std::move(error_);
        return false;
    }

  private:
    bool whole(Expr& out) {
        if (!ternary(out)) return false;
        skip_space();
        return pos_ == text_.size() || fail("unexpected", rest());
    }

    // `agauss(1k 'a*2', 3)`
    bool varied(Expr& out) {
        pos_ = text_.find('(');
        out.kind = Expr::Kind::Varied;
        out.name = ascii_lower(trim_end(text_.substr(0, pos_++)));
        for (;;) {
            skip_space(",");
            if (starts_with(rest(), ')')) return true;
            const string_view text = rest();
            const bool quoted = starts_with(text, '\'') || starts_with(text, '"');
            const std::size_t end = quoted ? text.find(text.front(), 1)
                                           : text.find_first_of(" \t\r\n,)");
            if (end == string_view::npos) return fail("`(` without `)`");
            const string_view argument = quoted ? text.substr(1, end - 1) : text.substr(0, end);
            if (!parse_expr(argument, out.parts.emplace_back(), error_)) return false;
            pos_ += quoted ? end + 1 : end;
        }
    }

    string_view rest() const { return text_.substr(pos_); }

    // `shown`, when given, comes after the message in backquotes.
    bool fail(string_view message, string_view shown = {}) {
        error_.kind = EvalError::Kind::Syntax;
        error_.name = on_one_line(trim_end(trim_start(text_)));
        error_.detail = message;
        if (!shown.empty()) error_.detail += " `" + on_one_line(shown) + "`";
        error_.detail += " at offset " + std::to_string(pos_);
        return false;
    }

    // Skips white space, the characters `also`, the `+` of a continuation line,
    // and a `$` comment that a line of the text ends with (golden/NOTES.md: line
    // breaks inside the open parentheses of an unquoted expression).
    // (quotes only come in the arguments of a call, `agauss(0,0,'2')`)
    void skip_space(string_view also = "'\"") {
        bool line_start = false;
        for (; pos_ < text_.size(); ++pos_) {
            char c = text_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || also.find(c) != string_view::npos) {
                continue;
            }
            const std::size_t end_of_line = c == '$' ? text_.find('\n', pos_) : string_view::npos;
            if (c == '\n') {
                line_start = true;
            } else if (c == '+' && line_start) {
                line_start = false;
            } else if (end_of_line != string_view::npos) {
                pos_ = end_of_line - 1;
            } else {
                break;
            }
        }
    }

    bool eat(string_view token) {
        skip_space();
        if (!starts_with(rest(), token)) return false;
        pos_ += token.size();
        return true;
    }

    bool nest() {
        if (++depth_ > kMaxExprNesting) return fail("expression nested too deeply");
        return true;
    }

    // `c ? a : b`
    bool ternary(Expr& out) {
        if (!nest()) return false;
        if (!binary(1, out)) return false;
        if (eat("?")) {
            Expr choice;
            choice.kind = Expr::Kind::Choice;
            choice.parts.resize(3);
            choice.parts[0] = std::move(out); // the condition
            if (!ternary(choice.parts[1])) return false;
            if (!eat(":")) return fail("`?` without `:`");
            if (!ternary(choice.parts[2])) return false;
            out = std::move(choice);
        }
        --depth_;
        return true;
    }

    const BinaryOp* next_op() {
        skip_space();
        for (const BinaryOp& op : kBinaryOps) {
            if (starts_with(rest(), op.text)) return &op;
        }
        return nullptr;
    }

    // Operands, with operators of the precedence `lowest` or more between them.
    // One operand alone stays as it is.
    bool binary(int lowest, Expr& out) {
        if (!unary(false, out)) return false;
        int chained = 0; // the precedence of the chain `out`
        for (;;) {
            const BinaryOp* found = next_op();
            if (found == nullptr || found->precedence < lowest) return true;
            pos_ += found->text.size();
            if (chained != found->precedence) start_chain(out);
            chained = found->precedence;
            out.ops.push_back(found->op);
            if (!binary(found->precedence + 1, out.parts.emplace_back())) return false;
        }
    }

    // A sign `-`, `+` or `!`, one at most, then a power. After `**`
    // (`in_power`) the sign takes the next operand only.
    bool unary(bool in_power, Expr& out) {
        if (!nest()) return false;
        Expr* operand = &out;
        if (eat("-")) {
            out.kind = Expr::Kind::Negate;
            operand = &out.parts.emplace_back();
        } else if (eat("!")) {
            out.kind = Expr::Kind::Not;
            operand = &out.parts.emplace_back();
        } else {
            (void)eat("+");
        }
        if (!(in_power ? primary(*operand) : power(*operand))) return false;
        --depth_;
        return true;
    }

    // `a ** b ** c`, from left to right.
    bool power(Expr& out) {
        if (!primary(out)) return false;
        bool is_chain = false;
        while (eat("**") || eat("^")) {
            if (!is_chain) start_chain(out);
            is_chain = true;
            out.ops.push_back(Op::Pow);
            if (!unary(true, out.parts.emplace_back())) return false;
        }
        return true;
    }

    bool primary(Expr& out) {
        skip_space();
        string_view text = rest();
        if (text.empty()) return fail("expected a value");
        Char first = first_char(text);
        if (first.code == '(') {
            ++pos_;
            if (!ternary(out)) return false;
            if (!eat(")")) return fail("`(` without `)`");
            return true;
        }
        if (is_ascii_digit(text.front()) || text.front() == '.') {
            ScannedNumber number;
            if (!scan_number(text, number) || !std::isfinite(number.value)) {
                return fail("bad number", text);
            }
            pos_ += number.len;
            out.kind = Expr::Kind::Number;
            out.number = number.value;
            return true;
        }
        if (!starts_name(first.code)) {
            return fail("unexpected", text.substr(0, first.len));
        }
        std::size_t len = 0;
        while (len < text.size()) {
            Char next = first_char(text.substr(len));
            if (!continues_name(next.code)) break;
            len += next.len;
        }
        out.name = ascii_lower(text.substr(0, len));
        pos_ += len;
        if (!eat("(")) {
            out.kind = Expr::Kind::Name;
            return true;
        }
        if (is_simulation_function(out.name)) return output(out);
        out.kind = Expr::Kind::Call;
        if (eat(")")) return true;
        for (;;) {
            if (!ternary(out.parts.emplace_back())) return false;
            if (eat(")")) return true;
            if (!eat(",")) return fail("bad arguments of", out.name);
        }
    }

    // The rest of `v(a,b)` after its `(`. The names of nodes are no
    // expressions: `v(in+,n[3])`.
    bool output(Expr& out) {
        out.kind = Expr::Kind::Output;
        out.name.push_back('(');
        for (std::size_t open = 1; open > 0; ++pos_) {
            const std::size_t end_of_word = pos_;
            skip_space();
            if (pos_ == text_.size()) return fail("`(` without `)`");
            const char c = text_[pos_];
            const char last = out.name.back();
            if (pos_ != end_of_word && last != '(' && last != ',' && c != ',' && c != ')') {
                out.name.push_back(' ');
            }
            if (c == '(') ++open;
            if (c == ')') --open;
            out.name.push_back(ascii_lower(c));
        }
        return true;
    }

    string_view text_;
    std::size_t pos_ = 0;
    std::size_t depth_ = 0;
    EvalError error_;
};

// Whether `text` is one call of a function whose value varies, and nothing else
bool is_varied_call(string_view text) {
    const std::size_t open = text.find('(');
    if (open == string_view::npos) return false;
    const string_view name = trim_end(text.substr(0, open));
    const string_view group = trim_end(text.substr(open));
    return (is_statistical(name) || is_optimized(name)) &&
           group_len(group, Group::Quotes) == group.size();
}

} // namespace

bool parse_expr(std::string_view text, Expr& out, EvalError& error, bool can_vary) {
    return ExprParser(text).parse(can_vary && is_varied_call(text), out, error);
}

string_view op_text(Op op) {
    for (const BinaryOp& known : kBinaryOps) {
        if (known.op == op) return known.text;
    }
    return "**";
}

namespace {

// An operand is in parentheses unless it is one word.
void write(const Expr& expr, bool is_operand, std::string& out) {
    using Kind = Expr::Kind;
    const bool is_word = expr.kind == Kind::Number ? !std::signbit(expr.number)
                                                   : expr.kind == Kind::Name ||
                                                         expr.kind == Kind::Output ||
                                                         expr.kind == Kind::Call;
    const bool parentheses = is_operand && !is_word;
    if (parentheses) out.push_back('(');
    switch (expr.kind) {
    case Kind::Number: out += exact_text(expr.number); break;
    case Kind::Name:
    case Kind::Output: out += expr.name; break;
    case Kind::Negate:
    case Kind::Not:
        out.push_back(expr.kind == Kind::Negate ? '-' : '!');
        write(expr.parts[0], true, out);
        break;
    case Kind::Chain:
        write(expr.parts[0], true, out);
        for (std::size_t k = 0; k < expr.ops.size(); ++k) {
            out += op_text(expr.ops[k]);
            write(expr.parts[k + 1], true, out);
        }
        break;
    case Kind::Choice:
        write(expr.parts[0], true, out);
        out.push_back('?');
        write(expr.parts[1], true, out);
        out.push_back(':');
        write(expr.parts[2], true, out);
        break;
    case Kind::Call:
    case Kind::Varied:
        out += expr.name;
        for (std::size_t k = 0; k < expr.parts.size(); ++k) {
            out.push_back(k == 0 ? '(' : ',');
            write(expr.parts[k], false, out);
        }
        out += expr.parts.empty() ? "()" : ")";
        break;
    }
    if (parentheses) out.push_back(')');
}

} // namespace

std::string expr_text(const Expr& expr) {
    std::string out;
    write(expr, false, out);
    return out;
}

} // namespace spice
