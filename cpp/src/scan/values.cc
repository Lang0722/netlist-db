#include "scan/values.h"

#include "scan/lines.h"
#include "scan/separators.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// --------------------------------------------- expressions without quotes

// Whether a `$` at `end` of `s`, an expression without quotes, is in a
// name: the word before it starts with a letter. After a number, a `$`
// starts a comment (`l=1u$ w=9u`). `named` is 0, or the offset after an
// earlier `$` that is in a name: the search for the start of the word
// stops there, so that many `$` in a word take linear time.
bool dollar_in_name(string_view s, std::size_t named, std::size_t end) {
    string_view text = s.substr(named, end - named);
    // The word: the letters, digits, `_`, `.` and `$` at the end of `text`
    std::size_t word_start = text.size();
    while (word_start > 0) {
        Char c = last_char(text.substr(0, word_start));
        if (word_char_len(text.substr(word_start - c.len)) == 0) break;
        word_start -= c.len;
    }
    string_view word = text.substr(word_start);
    return (named > 0 && word.size() == text.size()) || starts_with_letter_or_underscore(word);
}

// Whether a white space character from U+0080 (a no-break space, ...)
// starts at byte `at` of `s`.
bool is_wide_space_at(string_view s, std::size_t at) {
    unsigned char byte = static_cast<unsigned char>(s[at]);
    bool starts_wide_char = byte >= 0xC0;
    return starts_wide_char && is_whitespace(first_char(s.substr(at)).code);
}

// The length of the group in parentheses at the start of `s`, with its
// nested groups, or kNotFound when `s` does not start with a group that
// closes before a space, a quote, a `$` or the end of its statement. At
// the end of a line (after spaces and a `$` comment), the group goes on on
// the next `+` line: HSPICE reads `.param p=max(1k,` / `+ 3k)` as 3k.
std::size_t paren_group_len(string_view s) {
    if (!starts_with(s, '(')) return kNotFound;
    std::size_t depth = 0;
    std::size_t at = 0;
    while (at < s.size()) {
        char c = s[at];
        if (c == '(') {
            ++depth;
        } else if (c == ')') {
            --depth;
            if (depth == 0) return at + 1;
        } else if (c == '\'' || c == '"') {
            return kNotFound;
        } else if (is_space(c) || c == '\n' || c == '$') {
            // only spaces and a `$` comment up to the end of the line
            while (at < s.size() && is_space(s[at])) ++at;
            if (at < s.size() && s[at] == '$') at = s.find('\n', at);
            if (at >= s.size() || s[at] != '\n') return kNotFound;
            std::size_t next = plus_line_after(s.substr(at));
            if (next == kNotFound) return kNotFound;
            at += next;
            continue;
        } else if (c == '\f' || is_wide_space_at(s, at)) {
            // another white space ends the group
            return kNotFound;
        }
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
// characters, a `$` in a name, and `( ... )` groups that close on the line.
std::size_t unquoted_len(string_view s, Colon colon) {
    std::size_t end = 0;
    std::size_t named = 0;
    while (end < s.size()) {
        char c = s[end];
        if (c == '$' && dollar_in_name(s, named, end)) {
            ++end;
            named = end;
        } else if (c == ':' && colon == Colon::Ends) {
            break;
        } else if (std::size_t len = formula_char_len(s.substr(end)); len > 0) {
            end += len;
        } else if (c == '(') {
            std::size_t group = balanced_group_len(s.substr(end));
            if (group == kNotFound) break;
            end += group;
        } else {
            break;
        }
    }
    return end;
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
    bool two_chars = ((first == '<' || first == '>' || first == '=' || first == '!') && second == '=') ||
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
    std::size_t end = unquoted_len(body, Colon::Ends);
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
    c.skip(len);
}

// ------------------------------------------------------- values after `=`

// The functions whose arguments can hold quotes, when the call is the
// whole value: HSPICE runs `.param a=agauss(0,0,'2*p')`. It rejects quotes
// in any other group.
constexpr string_view kQuotedArgFunctions[] = {"agauss", "gauss", "aunif", "unif", "limit", "str"};

bool is_quoted_arg_function(string_view word) {
    for (string_view name : kQuotedArgFunctions) {
        if (equals_ignore_case(word, name)) return true;
    }
    return false;
}

// The length of the group in parentheses at the start of `s`, with its
// spaces, its `+` lines and the quotes of its arguments (none in a nested
// group), or kNotFound.
std::size_t group_with_quotes_len(string_view s) {
    std::size_t depth = 0;
    std::size_t at = 0;
    while (at < s.size()) {
        char c = s[at];
        if (c == '(') {
            ++depth;
        } else if (c == ')') {
            --depth;
            if (depth == 0) return at + 1;
        } else if (c == '\'' || c == '"') {
            const char stops[] = {c, '\n', '\0'};
            std::size_t close = s.find_first_of(stops, at + 1);
            if (close == kNotFound || depth > 1 || s[close] == '\n') return kNotFound;
            at = close;
        } else if (c == '\n') {
            std::size_t next = plus_line_after(s.substr(at));
            if (next == kNotFound) return kNotFound;
            at += next;
            continue;
        }
        ++at;
    }
    return kNotFound;
}

// `read_group_value` without the conditional values
bool read_plain_group_value(Cursor& c, Value& value) {
    const Cursor start = c;
    Cursor at = start;
    Value v;
    if (!read_value(at, v)) {
        Span text;
        if (!start.starts_with('(') || !read_assigned_formula(at, text)) return false;
        v = Value::expr(text);
    }
    // A word and a group right after it: a call, `max(1k, 3k)`.
    // (HSPICE stops on `'max'(1u,2u)`.)
    bool quoted = starts_with_any(start.rest, "'\"");
    if (v.is_expr() && at.starts_with('(') && !quoted) {
        Cursor call = start;
        Span text;
        if (read_assigned_formula(call, text)) {
            at = call;
            v = Value::expr(text);
        }
        string_view word = start.rest.substr(0, at.offset - start.offset);
        if (at.starts_with('(') && is_quoted_arg_function(word)) {
            std::size_t group = group_with_quotes_len(at.rest);
            bool goes_on = group != kNotFound &&
                           (formula_char_len(at.rest.substr(group)) > 0 ||
                            starts_with(at.rest.substr(group), '('));
            if (group != kNotFound && !goes_on) {
                at.skip_lines(group);
                v = Value::expr(trimmed_span_between(start, at));
            }
        }
    }
    c = at;
    value = v;
    return true;
}

} // namespace

std::size_t balanced_group_len(string_view s) {
    std::size_t depth = 0;
    for (std::size_t at = 0; at < s.size(); ++at) {
        char c = s[at];
        if (c == '\n' || c == '\'' || c == '"') return kNotFound;
        if (c == '(') ++depth;
        if (c == ')' && --depth == 0) return at + 1;
    }
    return kNotFound;
}

bool read_formula(Cursor& c, Span& text) {
    string_view s = c.rest;
    // a `*` starts a comment
    if (starts_with(s, '*')) return false;
    std::size_t end = 0;
    std::size_t named = 0;
    for (;;) {
        end += formula_run_len(s.substr(end));
        if (end < s.size() && s[end] == '$' && dollar_in_name(s, named, end)) {
            ++end;
            named = end;
            continue;
        }
        std::size_t group = paren_group_len(s.substr(end));
        if (group == kNotFound) break;
        end += group;
    }
    if (end == 0) return false;
    text = span_at(c, end);
    c.skip_lines(end);
    return true;
}

bool read_assigned_formula(Cursor& c, Span& text) {
    // a `*` starts a comment
    if (c.starts_with('*')) return false;
    std::size_t end = unquoted_len(c.rest, Colon::InValue);
    if (end == 0) return false;
    text = span_at(c, end);
    c.skip(end);
    return true;
}

bool read_quoted_expr(Cursor& c, Span& text) {
    Cursor at = c;
    Span inside;
    if (!read_quoted(at, '\'', inside)) return false;
    if (text_at(c, inside).find_first_of("{}") != kNotFound) return false;
    text = inside;
    c = at;
    return true;
}

bool read_value(Cursor& c, Value& value) {
    Span text;
    if (c.starts_with('\'') && read_quoted_expr(c, text)) {
        value = Value::expr(text);
        return true;
    }
    // HSPICE also reads an expression in double quotes: `size="2"`
    if (c.starts_with('"') && read_quoted(c, '"', text)) {
        value = Value::expr(text);
        return true;
    }

    Cursor after_number = c;
    double number = 0;
    bool is_number = read_number(after_number, number);
    // (a number that a white space ends: a formula stops there too)
    char next = after_number.peek();
    if (is_number && (after_number.at_end() || is_space(next) || next == '\n')) {
        value = Value::number(number);
        c = after_number;
        return true;
    }
    Cursor after_formula = c;
    bool is_formula = read_formula(after_formula, text);
    if (!is_number && !is_formula) return false;
    // A formula that reads more than the number is an expression without
    // quotes, like `2+2`.
    if (is_formula && (!is_number || after_formula.offset > after_number.offset)) {
        value = Value::expr(text);
        c = after_formula;
    } else {
        value = Value::number(number);
        c = after_number;
    }
    return true;
}

bool read_conditional_value(Cursor& c, Value& value) {
    std::size_t end = conditional_end(c.rest, kNotFound);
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
    if (cond_operator(at.rest, false, op_len) != CondOp::None) {
        std::size_t end = conditional_end(start.rest, at.offset - start.offset);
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
