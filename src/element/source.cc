// V and I lines: two nodes, then an optional DC value, AC magnitude and
// phase, transient function and `key=value` parameters (none: 0 V or 0 A).
//     V1 a 0 1.8
//     V1 a 0 DC 1.8 AC 1 90
//     V1 a 0 DC=1.8 AC=1,90
//     V1 a 0 PULSE(0 1 0 1n 1n 5n 10n)
//     V1 a 0 PWL 0 0 1n 1 R TD=1n
#include <string_view>

#include "element/families.h"
#include "element/shared.h"
#include "scan/items.h"
#include "scan/lines.h"
#include "scan/separators.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

bool is_function_name(string_view word) {
    return is_one_of(word, {"pulse", "sin", "exp", "pwl", "sffm", "am", "pat", "lfsr"});
}

// `DC`, `AC` or the name of a transient function
bool is_keyword(string_view word) {
    return equals_ignore_case(word, "dc") || equals_ignore_case(word, "ac") ||
           is_function_name(word);
}

// A value that is not a keyword. `SIN(0,1,1meg)` reads as one word, so the
// name before the `(` is tested too.
bool read_source_value(Cursor& c, TextValue& out) {
    Cursor at = c;
    if (!read_text_value(at, out)) return false;
    if (out.value.is_expr()) {
        string_view text = text_at(c, out.text);
        if (is_keyword(text.substr(0, text.find('(')))) return false;
    }
    c = at;
    return true;
}

// A value after its separator that is not a key
bool read_operand(Cursor& c, TextValue& out) {
    Cursor at = c;
    if (!read_after_sep(at, [&](Cursor& value) { return read_source_value(value, out); })) {
        return false;
    }
    if (eq_follows(at)) return false;
    c = at;
    return true;
}

bool read_comma(Cursor& c) {
    Cursor at = c;
    skip_spaces(at);
    if (!at.eat(',')) return false;
    c = at;
    return true;
}

// Commas are delimiters too: `AC=1,90`, `PWL 0n 0, 4n 0, 4.05n 5`
bool read_operand_after_comma(Cursor& c, TextValue& out) {
    if (read_operand(c, out)) return true;
    Cursor at = c;
    skip_spaces(at);
    if (!read_source_value(at, out)) return false;
    c = at;
    return true;
}

// The length after the `(` of a function up to its closing `)`, with nested
// parentheses, skipping `'...'` (which can go on on a `+` line) and comments.
// kNotFound when it does not close in its statement.
std::size_t arguments_len(string_view s) {
    std::size_t depth = 1;
    bool in_quotes = false;
    std::size_t named = 0; // after a `$` of a name
    std::size_t k = 0;
    while (k < s.size()) {
        char ch = s[k];
        if (ch == '\'') {
            in_quotes = !in_quotes;
        } else if (ch == '(' && !in_quotes) {
            ++depth;
        } else if (ch == ')' && !in_quotes) {
            if (--depth == 0) return k;
        } else if (ch == '$' && !in_quotes) {
            if (!dollar_in_name(s, named, k)) {
                k += line_len(s.substr(k)); // a comment
                continue;
            }
            named = k + 1;
        } else if (ch == '\n') {
            // The next line that is not blank or a comment must be a `+`
            // line, inside quotes too
            std::size_t next = plus_line_after(s.substr(k));
            if (next == kNotFound) return kNotFound;
            k += next;
            continue;
        }
        ++k;
    }
    return kNotFound;
}

// `R` after a PWL function: its repeat flag
bool is_repeat_flag(bool after_pwl, string_view word) {
    return after_pwl && equals_ignore_case(word, "r");
}

// `DC`, `AC`, a function name, or the repeat flag. (`inline` here and on
// `read_key_item`: tried at each item, they cost 1% of a parse out of line.)
inline bool read_keyword(Cursor& c, bool after_pwl, Span& word) {
    Cursor at = c;
    if (!read_name(at, word)) return false;
    string_view text = text_at(c, word);
    if (!is_keyword(text) && !is_repeat_flag(after_pwl, text)) return false;
    c = at;
    return true;
}

// `key=value`, with the text of the value
inline bool read_key_item(Cursor& c, KeyValue& kv, TextValue& value) {
    Cursor at = c;
    if (!read_name(at, kv.key)) return false;
    if (!read_equal(at, [&](Cursor& v) { return read_text_group_value(v, value); })) return false;
    kv.value = value.value;
    c = at;
    return true;
}

// The phase after the AC magnitude, if any: `AC 1 90`, `AC=1,90`. False when
// a `,` has no phase after it.
bool read_ac_phase(const Cursor& line, Cursor& c, bool after_pwl, TextValue& phase) {
    phase = TextValue();
    Cursor at = c;
    TextValue read;
    if (read_comma(at)) {
        if (!read_operand_after_comma(at, read)) return false;
        if (is_repeat_flag(after_pwl, text_at(line, read.text))) return false;
    } else {
        if (!read_operand(at, read)) return true;
        if (is_repeat_flag(after_pwl, text_at(line, read.text))) return true;
    }
    phase = read;
    c = at;
    return true;
}

// Whether a word of the arguments in parentheses ends at `c`
bool ends_argument(const Cursor& c) {
    char next = c.peek();
    return c.at_end() || is_space(next) || next == ',' || next == '\n' || next == '$';
}

// The word at `c` (at least one character) up to the next space, comma or
// line end outside quotes and parentheses
Span skip_word(Cursor& c) {
    const Cursor start = c;
    std::size_t depth = 0;
    char quote = 0; // the quote that is open, or 0
    std::size_t len = 0;
    for (; len < c.rest.size(); ++len) {
        char ch = c.rest[len];
        if (quote != 0) {
            if (ch == quote) quote = 0;
        } else if (ch == '\'' || ch == '"') {
            quote = ch;
        } else if (ch == '(') {
            ++depth;
        } else if (ch == ')') {
            if (depth > 0) --depth;
        } else if (depth == 0 && len > 0 && (is_space(ch) || ch == ',' || ch == '\n')) {
            break;
        }
    }
    c.skip_lines(len);
    return span_between(start, c);
}

// The arguments in the parentheses (`inside` ends before the `)`): values
// and `key=value` between spaces, commas and `+` lines
void read_args_inside(Cursor inside, bool pwl, Source& source) {
    bool in_values = true;
    for (;;) {
        read_list_sep(inside); // optional
        if (inside.at_end()) return;
        const Cursor start = inside;
        TextValue arg;
        KeyValue kv;
        TextValue value;
        Cursor at = start;
        if (read_text_value(at, arg) && ends_argument(at) &&
            (arg.value.is_number() || !eq_follows(at))) {
            inside = at;
            in_values = in_values && !is_repeat_flag(pwl, text_at(start, arg.text));
        } else if (at = start; read_key_item(at, kv, value) && ends_argument(at)) {
            arg = TextValue{span_between(start, at), Value()};
            source.func_params.push_back(kv);
            inside = at;
            in_values = false;
        } else {
            arg = TextValue{skip_word(inside), Value()};
        }
        source.func_args.push_back(arg);
        if (in_values) source.func_values = source.func_args.size();
    }
}

// The text between the parentheses, from after the `(` to after the `)`,
// without the spaces and `+` markers around it, and its arguments
bool read_args_in_parens(Cursor& c, bool pwl, string_view element, Source& source,
                         Failure& failure) {
    std::size_t len = arguments_len(c.rest);
    if (len == kNotFound) {
        return failure.set(messages::bad_source(
            element, "the `(` of its transient function does not close on its logical line"));
    }
    Cursor inside = c;
    inside.rest = inside.rest.substr(0, len);
    skip_optional_sep(inside);
    string_view text = inside.rest;
    while (!text.empty() && is_space(text.back())) text.remove_suffix(1);
    if (has_braces(text)) {
        return failure.set(messages::bad_source(
            element, "`{...}` in the arguments of its transient function: HSPICE rejects `{` "
                     "and `}`, also inside quotes. Write the expression in quotes without "
                     "braces, `'...'`"));
    }
    source.func_text = span_at(inside, text.size());
    inside.rest = text;
    read_args_inside(inside, pwl, source);
    c.skip_lines(len + 1);
    return true;
}

// The values up to the next keyword or `key=value`, spaces or commas between
// them. The values of a PWL end at its repeat flag, and can be absent before
// `PWLFILE=`.
bool read_args_without_parens(const Cursor& line, Cursor& c, bool pwl, string_view element,
                              Source& source, Failure& failure) {
    auto read_argument = [&](Cursor& at, TextValue& out) {
        Cursor next = at;
        bool found =
            read_comma(next) ? read_operand_after_comma(next, out) : read_operand(next, out);
        if (!found || is_repeat_flag(pwl, text_at(line, out.text))) return false;
        at = next;
        return true;
    };
    TextValue arg;
    if (!read_argument(c, arg)) {
        Cursor at = c;
        Span word;
        bool has_word = read_after_sep(at, [&](Cursor& w) { return read_name(w, word); });
        if (pwl && has_word && equals_ignore_case(text_at(line, word), "pwlfile")) {
            source.func_text = span_at(c, 0);
            return true;
        }
        return failure.set(
            messages::bad_source(element, "its transient function has no arguments"));
    }
    Span first = arg.text;
    do {
        source.func_args.push_back(arg);
    } while (read_argument(c, arg));
    source.func_values = source.func_args.size();
    source.func_text = Span(first.start, source.func_args.back().text.end(), first.line);
    return true;
}

// The arguments of a transient function, after its name: `PULSE(0,1,0,1n)`,
// `SIN (0 1 1meg)`, `PULSE 0 1 0 1n`
bool read_function_args(const Cursor& line, Cursor& c, bool pwl, string_view element,
                        Source& source, Failure& failure) {
    Cursor at = c;
    skip_optional_sep(at);
    if (!at.eat('(')) return read_args_without_parens(line, c, pwl, element, source, failure);
    if (!read_args_in_parens(at, pwl, element, source, failure)) return false;
    c = at;
    return true;
}

} // namespace

bool read_source(const Cursor& line, Cursor& c, string_view element, Source& source,
                 Failure& failure) {
    if (!read_two_nodes(c, source.n1, source.n2, failure)) return false;

    auto bad = [&](string_view what) { return failure.set(messages::bad_source(element, what)); };
    constexpr string_view kFunctionBeforeDc =
        "a transient function comes before `DC`, so HSPICE reads that `dc` as a parameter "
        "name and rejects the line. Write `DC` first";
    constexpr string_view kNoPhase = "the `,` after the AC magnitude has no AC phase after it";

    // After a PWL function, until its repeat flag: a bare `R` is that flag
    bool after_pwl = false;
    std::size_t items = 0;
    for (;; ++items) {
        KeyValue kv;
        TextValue value;
        Span word;
        if (read_after_sep(c, [&](Cursor& at) { return read_key_item(at, kv, value); })) {
            string_view key = text_at(line, kv.key);
            if (equals_ignore_case(key, "dc")) {
                if (source.func_name.is_set()) return bad(kFunctionBeforeDc);
                source.dc = value;
            } else if (equals_ignore_case(key, "ac")) {
                source.ac_mag = value;
                if (!read_ac_phase(line, c, after_pwl, source.ac_phase)) return bad(kNoPhase);
            } else {
                source.params.push_back(kv);
            }
        } else if (read_after_sep(c,
                                  [&](Cursor& at) { return read_keyword(at, after_pwl, word); })) {
            string_view keyword = text_at(line, word);
            if (equals_ignore_case(keyword, "r")) {
                // The repeat flag is `R=0`
                source.params.push_back(KeyValue{word, Value::number(0.0, word)});
                after_pwl = false;
            } else if (equals_ignore_case(keyword, "dc")) {
                if (source.func_name.is_set()) return bad(kFunctionBeforeDc);
                if (!read_operand(c, source.dc)) return bad("`DC` has no value after it");
            } else if (equals_ignore_case(keyword, "ac")) {
                if (!read_operand(c, source.ac_mag)) return bad("`AC` has no magnitude after it");
                if (!read_ac_phase(line, c, after_pwl, source.ac_phase)) return bad(kNoPhase);
            } else {
                if (source.func_name.is_set()) return bad("two transient functions. Write one");
                after_pwl = equals_ignore_case(keyword, "pwl");
                if (read_function_args(line, c, after_pwl, element, source, failure)) {
                    source.func_name = word;
                    continue;
                }
                // A function name with no arguments, alone: a parameter as the
                // value (`V1 a 0 exp`)
                Cursor next;
                if (items > 0 || !statement_ends(c, next)) return false;
                source.dc = TextValue{word, Value::expr(word)};
            }
        } else if (items == 0 && read_operand(c, value)) {
            source.dc = value; // a value with no keyword, as the first item
        } else {
            break;
        }
    }
    Cursor next;
    if (items == 0 && !statement_ends(c, next)) return no_value(c, element, "dc", failure);
    return true;
}

} // namespace spice
