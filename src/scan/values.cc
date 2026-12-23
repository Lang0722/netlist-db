#include "scan/values.h"

#include "scan/lines.h"
#include "scan/number.h"
#include "scan/separators.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// --------------------------------------------- expressions without quotes

// Whether a white space character from U+0080 (a no-break space, ...)
// starts at byte `at` of `s`.
bool is_wide_space_at(string_view s, std::size_t at) {
    unsigned char byte = static_cast<unsigned char>(s[at]);
    bool starts_wide_char = byte >= 0xC0;
    return starts_wide_char && is_whitespace(first_char(s.substr(at)).code);
}

// The length of the `{...}` at the start of `s`, or kNotFound
std::size_t braces_len(string_view s) {
    if (!starts_with(s, '{')) return kNotFound;
    std::size_t depth = 0;
    for (std::size_t at = 0; at < s.size();) {
        if (s[at] == '\n') {
            const std::size_t next = plus_line_after(s.substr(at));
            if (next == kNotFound) return kNotFound;
            at += next;
            continue;
        }
        if (s[at] == '{') ++depth;
        if (s[at] == '}' && --depth == 0) return at + 1;
        ++at;
    }
    return kNotFound;
}

// What a `:` is to `unquoted_len`
enum class Colon {
    InValue, // a character of the value (`a:b`)
    Ends,    // the end of the text: in a conditional value, `:` is an operator
};

// The length of the expression without quotes at the start of `s`: formula
// characters, a `$` in a name, and groups in parentheses or braces
std::size_t unquoted_len(string_view s, Colon colon, Group holds) {
    std::size_t end = 0;
    std::size_t named = 0;
    for (;;) {
        string_view run = s.substr(end, formula_run_len(s.substr(end)));
        if (colon == Colon::Ends) run = run.substr(0, run.find(':'));
        end += run.size();
        if (end < s.size() && s[end] == '$' && dollar_in_name(s, named, end)) {
            named = ++end;
            continue;
        }
        std::size_t group = group_len(s.substr(end), holds);
        if (group == kNotFound) group = braces_len(s.substr(end));
        if (group == kNotFound) return end;
        end += group;
    }
}

// ------------------------------------------------------ conditional values
//
// A conditional value is parts joined by operators, with no space between
// them. A part is any number of `!`, then an expression without quotes
// that a `:` ends, which is not only signs and arithmetic operators and
// does not start with `*`. An operator is `?`, the `:` of an open `?`, a
// comparison (`<`, `>`, `<=`, `>=`, `==`, `!=`), `&&` or `||`. A lone `=`
// is not one: it starts the next `key=value`. The part between a `?` and
// its `:` holds no comparison, `&&` or `||` outside parentheses (HSPICE
// rejects them there).

enum class CondOp {
    None,
    Question, // `?`
    Colon,    // the `:` of an open `?`
    Binary,   // a comparison, `&&` or `||`
};

// The operator of a conditional value at the start of `s`, and its length.
// A `:` is one only while a `?` is open. The longest operator wins.
CondOp cond_operator(string_view s, bool question_open, std::size_t& len) {
    if (s.empty()) return CondOp::None;
    char first = s[0];
    char second = s.size() > 1 ? s[1] : '\0';
    len = 1;
    if (first == '?') return CondOp::Question;
    if (first == ':' && question_open) return CondOp::Colon;
    bool two_chars =
        ((first == '<' || first == '>' || first == '=' || first == '!') && second == '=') ||
        (first == '&' && second == '&') || (first == '|' && second == '|');
    if (two_chars) {
        len = 2;
        return CondOp::Binary;
    }
    if (first == '<' || first == '>') return CondOp::Binary;
    return CondOp::None;
}

// The length of the part of a conditional value at the start of `s`, or
// kNotFound when there is none. `negated` is set when it starts with `!`.
std::size_t cond_part_len(string_view s, bool& negated) {
    std::size_t bangs = 0;
    // (the `!` of `!=` is an operator)
    while (bangs < s.size() && s[bangs] == '!' && !(bangs + 1 < s.size() && s[bangs + 1] == '=')) {
        ++bangs;
    }
    string_view body = s.substr(bangs);
    std::size_t end = unquoted_len(body, Colon::Ends, Group::Spaces);
    bool has_operand = body.substr(0, end).find_first_not_of("+-*/^") != kNotFound;
    if (!has_operand || starts_with(body, '*')) return kNotFound;
    negated = bangs > 0;
    return bangs + end;
}

// The end of the conditional value at the start of `s`: its longest start
// that is one. kNotFound when no start of `s` that is longer than the
// first part is a conditional value.
//
// `first_part_end` is the end of the first part when the reader of plain
// values read it; kNotFound when the first part is read here (a value that
// starts with `!`, or with `(`).
std::size_t conditional_end(string_view s, std::size_t first_part_end) {
    std::size_t at = 0;          // the end of the last part read
    std::size_t open = 0;        // the number of `?` with no `:` yet
    bool has_operator = false;   // an operator or a `!` was read
    std::size_t end = kNotFound; // the end of the longest conditional value read

    if (first_part_end == kNotFound) {
        bool negated = false;
        at = cond_part_len(s, negated);
        if (at == kNotFound) return kNotFound;
        has_operator = negated;
        if (has_operator) end = at;
    } else {
        if (s.substr(0, first_part_end).find_first_of("'\"\n") != kNotFound) return kNotFound;
        at = first_part_end;
    }

    // One operator and the part after it at a time
    for (;;) {
        std::size_t op_len = 0;
        CondOp op = cond_operator(s.substr(at), open > 0, op_len);
        if (op == CondOp::None) break;
        // (a `?` part holds no comparison)
        if (op == CondOp::Binary && open > 0) break;
        bool negated = false;
        std::size_t part = cond_part_len(s.substr(at + op_len), negated);
        if (part == kNotFound) break;
        if (op == CondOp::Question) ++open;
        if (op == CondOp::Colon) --open;
        at += op_len + part;
        has_operator = true;
        if (open == 0) end = at;
    }
    return end;
}

// Sets `value` to the expression of the first `len` bytes at `c`, and
// moves over them.
void take_expr(Cursor& c, std::size_t len, Value& value) {
    value = Value::expr(span_at(c, len));
    c.skip_lines(len);
}

// ------------------------------------------------------- values after `=`

// The functions whose arguments can hold quotes, when the call is the
// whole value: HSPICE runs `.param a=agauss(0,0,'2*p')`. It rejects quotes
// in any other group.
bool is_quoted_arg_function(string_view word) {
    return is_statistical(word) || is_optimized(word) || equals_ignore_case(word, "str");
}

// Formula characters, a `$` in a name, and groups: `2*(a+b)`
bool read_formula(Cursor& c, Span& text, Group holds) {
    // a `*` starts a comment
    if (c.starts_with('*')) return false;
    const std::size_t end = unquoted_len(c.rest(), Colon::InValue, holds);
    if (end == 0) return false;
    text = span_at(c, end);
    c.skip_lines(end);
    return true;
}

// The word at the start of `s`: up to a space, a quote, a parenthesis, `,`,
// `=`, `$` or an operator of a condition
string_view word_at(string_view s) {
    const string_view run = s.substr(0, name_run_len(s, false));
    return run.substr(0, run.find_first_of("<>!|&?"));
}

bool read_value(Cursor& c, Value& value, Group holds) {
    Span text;
    // HSPICE also reads an expression in double quotes: `size="2"`
    if (read_quoted(c, '\'', text) || read_quoted(c, '"', text)) {
        value = Value::expr(text, true);
        return true;
    }

    Cursor after_number = c;
    double number = 0;
    bool is_number = read_number(after_number, number);
    // (a number that a white space ends: a formula stops there too)
    char next = after_number.peek();
    if (is_number && (after_number.at_end() || is_space(next) || next == '\n')) {
        value = Value::number(number, span_between(c, after_number));
        c = after_number;
        return true;
    }
    if (is_number) {
        const string_view word = word_at(c.rest());
        if (word.size() > after_number.offset - c.offset && word_is_number(word, number)) {
            value = Value::number(number, span_at(c, word.size()));
            c.skip(word.size());
            return true;
        }
    }
    Cursor after_formula = c;
    bool is_formula = read_formula(after_formula, text, holds);
    if (!is_number && !is_formula) return false;
    // A formula that reads more than the number is an expression without
    // quotes, like `2+2`.
    if (is_formula && (!is_number || after_formula.offset > after_number.offset)) {
        value = Value::expr(text);
        c = after_formula;
    } else {
        value = Value::number(number, span_between(c, after_number));
        c = after_number;
    }
    return true;
}

// `read_group_value` without the conditional values
bool read_plain_group_value(Cursor& c, Value& value) {
    const Cursor start = c;
    if (!read_value(c, value, Group::Spaces)) return false;
    // (HSPICE stops on `'max'(1u,2u)`)
    if (value.is_expr() && !value.quoted() && c.starts_with('(') &&
        is_quoted_arg_function(text_at(c, value.text()))) {
        const std::size_t group = group_len(c.rest(), Group::Quotes);
        const bool goes_on = group != kNotFound &&
                             (formula_char_len(c.rest().substr(group)) > 0 ||
                              starts_with(c.rest().substr(group), '('));
        if (group != kNotFound && !goes_on) {
            c.skip_lines(group);
            value = Value::expr(span_between(start, c));
        }
    }
    return true;
}

} // namespace

bool is_statistical(string_view function) {
    return is_one_of(function, {"agauss", "gauss", "aunif", "unif", "limit"});
}

bool is_optimized(string_view function) {
    return equals_ignore_case(function.substr(0, 3), "opt");
}

std::size_t group_len(string_view s, Group holds) {
    if (!starts_with(s, '(')) return kNotFound;
    std::size_t depth = 0;
    std::size_t at = 0;
    while (at < s.size()) {
        const char c = s[at];
        if (c == '\'' || c == '"') {
            const char stops[] = {c, '\n', '\0'};
            const std::size_t close = s.find_first_of(stops, at + 1);
            const bool argument = holds == Group::Quotes && depth == 1;
            if (!argument || close == kNotFound || s[close] == '\n') return kNotFound;
            at = close;
        } else if (is_space(c) || c == '\n' || (c == '$' && !dollar_in_name(s, 0, at))) {
            // spaces, or the end of the line after a `$` comment
            at = after_spaces(s, at);
            if (at < s.size() && s[at] == '$') at = s.find('\n', at);
            if (at >= s.size()) return kNotFound;
            if (s[at] == '\n') {
                const std::size_t next = plus_line_after(s.substr(at));
                if (next == kNotFound) return kNotFound;
                at += next;
            } else if (holds == Group::NoSpaces) {
                return kNotFound;
            }
            continue;
        } else if (holds == Group::NoSpaces && is_wide_space_at(s, at)) {
            return kNotFound;
        } else if (c == '{') {
            const std::size_t braces = braces_len(s.substr(at));
            if (braces == kNotFound) return kNotFound;
            at += braces;
            continue;
        }
        if (c == '(') ++depth;
        if (c == ')' && --depth == 0) return at + 1;
        ++at;
    }
    return kNotFound;
}

bool read_value(Cursor& c, Value& value) { return read_value(c, value, Group::NoSpaces); }

bool read_conditional_value(Cursor& c, Value& value) {
    std::size_t end = conditional_end(c.rest(), kNotFound);
    if (end == kNotFound) return false;
    take_expr(c, end, value);
    return true;
}

bool read_group_value(Cursor& c, Value& value) {
    const Cursor start = c;
    Cursor at = start;
    Value v;
    if (!read_plain_group_value(at, v)) {
        return start.starts_with('!') && read_conditional_value(c, value);
    }
    // The one test that a value with no operator pays
    std::size_t op_len = 0;
    if (cond_operator(at.rest(), false, op_len) != CondOp::None) {
        std::size_t end = conditional_end(start.rest(), at.offset - start.offset);
        if (end != kNotFound) {
            take_expr(c, end, value);
            return true;
        }
    }
    c = at;
    value = v;
    return true;
}

bool read_assigned_value(Cursor& c, Value& value) {
    const Cursor start = c;
    Cursor at = start;
    Value v;
    if (!read_group_value(at, v)) return false;
    if (v.is_number()) {
        // `tc=0,0`: more numbers, each after a `,`
        bool list = false;
        for (;;) {
            Cursor more = at;
            double number = 0;
            if (!more.eat(',') || !read_number(more, number)) break;
            at = more;
            list = true;
        }
        if (list) v = Value::expr(trimmed_span_between(start, at));
    }
    c = at;
    value = v;
    return true;
}

std::size_t conditional_operator_at(string_view text) {
    std::size_t depth = 0;
    for (std::size_t at = 0; at < text.size(); ++at) {
        char c = text[at];
        if (c == '(') {
            ++depth;
        } else if (c == ')') {
            if (depth > 0) --depth;
        } else if (depth == 0 && string_view("?<>!&|=").find(c) != kNotFound) {
            return at;
        }
    }
    return kNotFound;
}

} // namespace spice
