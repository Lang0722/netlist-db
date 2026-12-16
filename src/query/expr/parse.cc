#include "query/expr/parse.h"

#include <algorithm>
#include <unordered_set>
#include <utility>

#include "scan/number.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::size_t;
using std::string;
using std::string_view;

// The depth of the parser and the height of a tree stay below this.
constexpr size_t kMaxDepth = 256;

// How tightly a sign binds its operand: tighter than `* /`, looser than
// `**`. The operand binds at least as tightly as the operator before the
// sign, which gives `2**-3**2` its meaning.
constexpr int kSignPower = 16;

// How tightly `?:` binds on its left and on its right
constexpr int kTernaryLeft = 3;
constexpr int kTernaryRight = 2;

// How tightly `op` binds on its left and on its right. The right is the
// tighter one: every operator associates to the left.
int left_power(BinOp op) {
    switch (op) {
    case BinOp::Or: return 4;
    case BinOp::And: return 6;
    case BinOp::Eq:
    case BinOp::Ne: return 8;
    case BinOp::Lt:
    case BinOp::Le:
    case BinOp::Gt:
    case BinOp::Ge: return 10;
    case BinOp::Add:
    case BinOp::Sub: return 12;
    case BinOp::Mul:
    case BinOp::Div: return 14;
    case BinOp::Pow: return 18;
    }
    return 0;
}

int right_power(BinOp op) { return left_power(op) + 1; }

// What groups a part of an expression
enum class Group : std::uint8_t { Paren, Brace, Quote };

// The closing sign of `group`, as a message names it
string_view closer(Group group) {
    switch (group) {
    case Group::Paren: return "')'";
    case Group::Brace: return "'}'";
    case Group::Quote: return "closing quote";
    }
    return {};
}

struct Token {
    enum class Kind : std::uint8_t {
        Num,
        Ident,
        Op, // also the signs `+` and `-`
        Not,
        Open,
        Close,
        Comma,
        Question,
        Colon,
        End,
    };
    Kind kind = Kind::End;
    BinOp op = BinOp::Add;      // Op
    Group group = Group::Paren; // Open, Close
    double num = 0;             // Num
    string name;                // Ident: in lower case
    size_t offset = 0;          // where it starts in the text
};

// The white space of an expression
bool is_blank(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

bool is_digit(char c) { return c >= '0' && c <= '9'; }

bool is_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// The character that starts at byte `at` of `text`, which may be more
// than one byte
string_view character_at(string_view text, size_t at) {
    auto lead = static_cast<unsigned char>(text[at]);
    size_t len = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
    return text.substr(at, len);
}

// Reads the operator or sign at byte `at` of `text` into `token`, and
// its length into `len`. False when there is none.
bool read_sign(string_view text, size_t at, bool& in_quote, Token& token, size_t& len) {
    using Kind = Token::Kind;
    char c = text[at];
    char next = at + 1 < text.size() ? text[at + 1] : '\0';
    auto op = [&](BinOp o, size_t n) {
        token.kind = Kind::Op;
        token.op = o;
        len = n;
        return true;
    };
    auto group = [&](Kind kind, Group g) {
        token.kind = kind;
        token.group = g;
        return true;
    };
    auto other = [&](Kind kind) {
        token.kind = kind;
        return true;
    };
    len = 1;
    switch (c) {
    case '*': return next == '*' ? op(BinOp::Pow, 2) : op(BinOp::Mul, 1);
    case '^': return op(BinOp::Pow, 1);
    case '/': return op(BinOp::Div, 1);
    case '+': return op(BinOp::Add, 1);
    case '-': return op(BinOp::Sub, 1);
    case '<': return next == '=' ? op(BinOp::Le, 2) : op(BinOp::Lt, 1);
    case '>': return next == '=' ? op(BinOp::Ge, 2) : op(BinOp::Gt, 1);
    case '=': return next == '=' && op(BinOp::Eq, 2);
    case '!': return next == '=' ? op(BinOp::Ne, 2) : other(Kind::Not);
    case '&': return next == '&' && op(BinOp::And, 2);
    case '|': return next == '|' && op(BinOp::Or, 2);
    case '(': return group(Kind::Open, Group::Paren);
    case ')': return group(Kind::Close, Group::Paren);
    case '{': return group(Kind::Open, Group::Brace);
    case '}': return group(Kind::Close, Group::Brace);
    case '\'':
        in_quote = !in_quote;
        return group(in_quote ? Kind::Open : Kind::Close, Group::Quote);
    case ',': return other(Kind::Comma);
    case '?': return other(Kind::Question);
    case ':': return other(Kind::Colon);
    default: return false;
    }
}

// Splits `text` into `tokens`; the last one is End. False with `error`
// at a character that starts no token.
bool read_tokens(string_view text, std::vector<Token>& tokens, ExprError& error) {
    size_t at = 0;
    bool in_quote = false;
    for (;;) {
        while (at < text.size() && is_blank(text[at])) ++at;
        Token token;
        token.offset = at;
        if (at == text.size()) {
            tokens.push_back(std::move(token));
            return true;
        }
        char c = text[at];
        size_t len = 0;
        if (is_digit(c) || c == '.') {
            ScannedNumber number;
            if (!scan_number(text.substr(at), number)) {
                error = {"expected a digit after '.'", at};
                return false;
            }
            token.kind = Token::Kind::Num;
            token.num = number.value;
            len = number.len;
        } else if (is_letter(c) || c == '_') {
            len = 1;
            while (at + len < text.size() &&
                   (is_letter(text[at + len]) || is_digit(text[at + len]) || text[at + len] == '_')) {
                ++len;
            }
            token.kind = Token::Kind::Ident;
            token.name = ascii_lower(text.substr(at, len));
        } else if (!read_sign(text, at, in_quote, token, len)) {
            error = {"unexpected character '" + string(character_at(text, at)) + "'", at};
            return false;
        }
        tokens.push_back(std::move(token));
        at += len;
    }
}

// The parser: each operator has a power on its left and on its right,
// and a value takes the operators after it that bind at least as tightly
// as the one before it (the method of Pratt).
class Parser {
  public:
    Parser(std::vector<Token> tokens, ExprError& error)
        : tokens_(std::move(tokens)), error_(error) {}

    bool parse(Expr& out) {
        size_t height = 0;
        if (!expression(0, 0, out, height)) return false;
        const Token& rest = peek();
        if (rest.kind == Token::Kind::End) return true;
        if (rest.kind == Token::Kind::Close) return fail("unmatched " + string(closer(rest.group)));
        return fail("expected an operator");
    }

  private:
    using Kind = Token::Kind;

    const Token& peek() const { return tokens_[pos_]; }

    // Takes the token at the place of the parser. The parser stays at End.
    Token take() {
        Token token = std::move(tokens_[pos_]);
        if (pos_ + 1 < tokens_.size()) ++pos_;
        return token;
    }

    // An error at the token at the place of the parser
    bool fail(string message) { return fail_at(std::move(message), peek().offset); }

    bool fail_at(string message, size_t offset) {
        error_ = {std::move(message), offset};
        return false;
    }

    bool at_group(Kind kind, Group group) const {
        return peek().kind == kind && peek().group == group;
    }

    bool check_height(size_t height) {
        return height < kMaxDepth || fail("expression is too long (nested too deeply)");
    }

    // An expression whose operators bind at least as tightly as
    // `min_power`. `depth` is how deep the parser is; `height` becomes
    // the height of the tree `out`.
    bool expression(int min_power, size_t depth, Expr& out, size_t& height) {
        if (depth >= kMaxDepth) return fail("expression is nested too deeply");
        if (!value(min_power, depth, out, height)) return false;
        for (;;) {
            if (peek().kind == Kind::Question) {
                if (kTernaryLeft < min_power) return true;
                if (!ternary(depth, out, height)) return false;
                continue;
            }
            if (peek().kind != Kind::Op) return true;
            BinOp op = peek().op;
            if (left_power(op) < min_power) return true;
            take();
            Expr right;
            size_t right_height = 0;
            if (!expression(right_power(op), depth + 1, right, right_height)) return false;
            Expr binary;
            binary.kind = Expr::Kind::Binary;
            binary.binary = op;
            binary.parts.push_back(std::move(out));
            binary.parts.push_back(std::move(right));
            out = std::move(binary);
            height = 1 + std::max(height, right_height);
            if (!check_height(height)) return false;
        }
    }

    // `? a : b` after the condition `out`; the parser is at the `?`
    bool ternary(size_t depth, Expr& out, size_t& height) {
        take();
        Expr then_value;
        Expr else_value;
        size_t then_height = 0;
        size_t else_height = 0;
        if (!expression(0, depth + 1, then_value, then_height)) return false;
        if (peek().kind != Kind::Colon) return fail("expected ':'");
        take();
        if (!expression(kTernaryRight, depth + 1, else_value, else_height)) return false;
        Expr choice;
        choice.kind = Expr::Kind::Ternary;
        choice.parts.push_back(std::move(out));
        choice.parts.push_back(std::move(then_value));
        choice.parts.push_back(std::move(else_value));
        out = std::move(choice);
        height = 1 + std::max({height, then_height, else_height});
        return check_height(height);
    }

    // A number, a name, a call, a group, or a sign with its operand.
    // `min_power` is the power of the operator before it.
    bool value(int min_power, size_t depth, Expr& out, size_t& height) {
        Token token = take();
        height = 1;
        switch (token.kind) {
        case Kind::Num:
            out.kind = Expr::Kind::Num;
            out.num = token.num;
            return true;
        case Kind::Ident:
            out.name = std::move(token.name);
            if (at_group(Kind::Open, Group::Paren)) return call(depth, out, height);
            out.kind = Expr::Kind::Ident;
            return true;
        case Kind::Open:
            if (!expression(0, depth + 1, out, height)) return false;
            if (!at_group(Kind::Close, token.group)) {
                return fail("expected " + string(closer(token.group)));
            }
            take();
            return true;
        case Kind::Op:
            if (token.op == BinOp::Sub) return sign(UnOp::Neg, min_power, depth, out, height);
            if (token.op == BinOp::Add) return sign(UnOp::Plus, min_power, depth, out, height);
            break;
        case Kind::Not: return sign(UnOp::Not, min_power, depth, out, height);
        default: break;
        }
        return fail_at("expected a value", token.offset);
    }

    // The operand of the sign `op`, which was taken
    bool sign(UnOp op, int min_power, size_t depth, Expr& out, size_t& height) {
        Expr operand;
        if (!expression(std::max(kSignPower, min_power), depth + 1, operand, height)) return false;
        out.kind = Expr::Kind::Unary;
        out.unary = op;
        out.parts.push_back(std::move(operand));
        ++height;
        return true;
    }

    // The arguments of the call of `out.name`; the parser is at the `(`
    bool call(size_t depth, Expr& out, size_t& height) {
        take();
        out.kind = Expr::Kind::Call;
        height = 0;
        if (at_group(Kind::Close, Group::Paren)) {
            take();
        } else {
            for (;;) {
                Expr argument;
                size_t argument_height = 0;
                if (!expression(0, depth + 1, argument, argument_height)) return false;
                out.parts.push_back(std::move(argument));
                height = std::max(height, argument_height);
                Token after = take();
                if (after.kind == Kind::Close && after.group == Group::Paren) break;
                if (after.kind != Kind::Comma) return fail_at("expected ',' or ')'", after.offset);
            }
        }
        ++height;
        return true;
    }

    std::vector<Token> tokens_;
    size_t pos_ = 0;
    ExprError& error_;
};

void add_free_names(const Expr& expr, std::unordered_set<string_view>& seen,
                    std::vector<string>& names) {
    if (expr.kind == Expr::Kind::Ident && seen.insert(expr.name).second) {
        names.push_back(expr.name);
    }
    for (const Expr& part : expr.parts) add_free_names(part, seen, names);
}

} // namespace

string_view op_text(BinOp op) {
    switch (op) {
    case BinOp::Pow: return "**";
    case BinOp::Mul: return "*";
    case BinOp::Div: return "/";
    case BinOp::Add: return "+";
    case BinOp::Sub: return "-";
    case BinOp::Lt: return "<";
    case BinOp::Le: return "<=";
    case BinOp::Gt: return ">";
    case BinOp::Ge: return ">=";
    case BinOp::Eq: return "==";
    case BinOp::Ne: return "!=";
    case BinOp::And: return "&&";
    case BinOp::Or: return "||";
    }
    return {};
}

string to_string(const ExprError& error) {
    return error.message + " at offset " + std::to_string(error.offset);
}

bool parse_expr(string_view text, Expr& out, ExprError& error) {
    std::vector<Token> tokens;
    if (!read_tokens(text, tokens, error)) return false;
    out = Expr();
    return Parser(std::move(tokens), error).parse(out);
}

bool is_one_name(string_view text) {
    Expr expr;
    ExprError error;
    return parse_expr(text, expr, error) && expr.kind == Expr::Kind::Ident;
}

std::vector<string> free_names(const Expr& expr) {
    std::vector<string> names;
    std::unordered_set<string_view> seen;
    add_free_names(expr, seen, names);
    return names;
}

} // namespace spice::query
