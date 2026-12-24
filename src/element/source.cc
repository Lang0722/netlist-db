// V, I and P lines: the nodes, then an optional DC value, AC magnitude and
// phase, transient function and `key=value` parameters (none: 0 V or 0 A).
//     V1 a 0 1.8
//     V1 a 0 DC 1.8 AC 1 90
//     V1 a 0 DC=1.8 AC=1,90
//     V1 a 0 PULSE(0 1 0 1n 1n 5n 10n)
//     V1 a 0 PWL 0 0 1n 1 R TD=1n
//     V1 a 0 1 HB 1 0 1 1         for harmonic balance: also HBAC and SNAC
//     P1 a 0 port=1 z0=50 AC 1    a port: 2 nodes, 3 or 5
#include <string_view>

#include "element/families.h"
#include "element/shared.h"
#include "element/source_function.h"
#include "scan/items.h"
#include "scan/lines.h"
#include "scan/separators.h"
#include "scan/values.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// `DC`, `AC` or the name of a transient function
bool is_keyword(string_view word) {
    return equals_ignore_case(word, "dc") || equals_ignore_case(word, "ac") ||
           is_source_function(word);
}

// `SIN(0,1,1meg)` reads as one word: the name before the `(`
bool starts_with_keyword(string_view word) { return is_keyword(word.substr(0, word.find('('))); }

bool is_rf_word(string_view word) { return is_one_of(word, {"hb", "hbac", "snac"}); }

// `HB`, `HBAC` or `SNAC` before another word, when it ends at `after`. The last word of a line
// is the name of a parameter (deck `rf_param`).
bool is_rf_keyword(const Cursor& after, string_view word) {
    if (!is_rf_word(word)) return false;
    Cursor at = after;
    Value next;
    return read_list_sep(at) && read_value(at, next) && !eq_follows(at) &&
           !starts_with_keyword(text_at(at, next.written()));
}

// A value that is not a keyword
bool read_source_value(Cursor& c, Value& out) {
    Cursor at = c;
    if (!read_value(at, out)) return false;
    if (out.is_expr()) {
        const string_view word = text_at(c, out.written());
        if (starts_with_keyword(word) || is_rf_keyword(at, word)) return false;
    }
    c = at;
    return true;
}

// A value after its separator that is not a key
bool read_operand(Cursor& c, Value& out) {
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
bool read_operand_after_comma(Cursor& c, Value& out) {
    if (read_operand(c, out)) return true;
    Cursor at = c;
    skip_spaces(at);
    if (!read_source_value(at, out)) return false;
    c = at;
    return true;
}

// The next argument, after a comma or not
bool read_argument(Cursor& c, Value& out) {
    Cursor at = c;
    if (!(read_comma(at) ? read_operand_after_comma(at, out) : read_operand(at, out))) return false;
    c = at;
    return true;
}

// The numbers after `key`, one item for each; false with none. (`HB` and the others are no
// numbers there, also when a parameter has the name: deck `rf_hb_hbac`.)
bool read_rf_numbers(Cursor& c, Span key, std::vector<KeyValue>& params) {
    const std::size_t before = params.size();
    KeyValue item;
    item.key = key;
    for (Cursor at = c; read_argument(at, item.value); c = at) {
        if (is_rf_word(text_at(at, item.value.written()))) break;
        params.push_back(item);
    }
    return params.size() > before;
}

// The length after the `(` of a function up to its closing `)`, with nested
// parentheses, skipping `'...'` (which can go on on a `+` line) and comments,
// also from a `*` between the arguments. kNotFound when it does not close in
// its statement.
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
        } else if (ch == '*' && !in_quotes && depth == 1 && k > 0 && is_space(s[k - 1])) {
            k += line_len(s.substr(k));
            continue;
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

// `R` in or after a PWL function: its repeat
bool is_repeat(bool after_pwl, string_view word) {
    return after_pwl && equals_ignore_case(word, "r");
}

// The repeat of a PWL, from after its `R`, the word `key`: `R 1n` is `R=1n`,
// and `R` alone is `R=0` (decks `pwl_repeat_*`)
KeyValue read_repeat(Cursor& c, Span key) {
    Cursor at = c;
    Value value;
    if (!read_argument(at, value) || is_repeat(true, text_at(c, value.written()))) {
        return KeyValue{key, Value::number(0.0, key)};
    }
    c = at;
    return KeyValue{key, value};
}

// `DC`, `AC`, `HB`, a function name, or the `R` of a PWL. (`inline` here and on
// `read_key_item`: tried at each item, they cost 1% of a parse out of line.)
inline bool read_keyword(Cursor& c, bool after_pwl, Span& word) {
    Cursor at = c;
    if (!read_name(at, word)) return false;
    string_view text = text_at(c, word);
    if (!is_keyword(text) && !is_repeat(after_pwl, text) && !is_rf_keyword(at, text)) return false;
    c = at;
    return true;
}

// `key=value`, where a comma ends the value (`AC=1,90`)
inline bool read_key_item(Cursor& c, KeyValue& kv) {
    Cursor at = c;
    if (!read_name(at, kv.key)) return false;
    if (!read_equal(at, [&](Cursor& v) { return read_assigned_value(v, kv.value); })) return false;
    c = at;
    return true;
}

// The phase after the AC magnitude, if any: `AC 1 90`, `AC=1,90`. False when
// a `,` has no phase after it.
bool read_ac_phase(Cursor& c, bool after_pwl, Value& phase) {
    phase = Value();
    Cursor at = c;
    Value read;
    if (read_comma(at)) {
        if (!read_operand_after_comma(at, read)) return false;
        if (is_repeat(after_pwl, text_at(c, read.written()))) return false;
    } else {
        if (!read_operand(at, read)) return true;
        if (is_repeat(after_pwl, text_at(c, read.written()))) return true;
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
    for (; len < c.rest().size(); ++len) {
        char ch = c.rest()[len];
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
        Cursor rest;
        if (statement_ends(inside, rest)) return;
        const Cursor start = inside;
        Value arg;
        KeyValue kv;
        Cursor at = start;
        if (read_value(at, arg) && ends_argument(at) && (arg.is_number() || !eq_follows(at))) {
            inside = at;
            if (is_repeat(pwl, text_at(start, arg.written()))) {
                source.func_params.push_back(read_repeat(inside, arg.written()));
                arg = Value::word(span_between(start, inside));
                in_values = false;
            }
        } else if (at = start; read_key_item(at, kv) && ends_argument(at)) {
            arg = Value::word(span_between(start, at));
            source.func_params.push_back(kv);
            inside = at;
            in_values = false;
        } else {
            arg = Value::word(skip_word(inside));
        }
        source.func_args.push_back(arg);
        if (in_values) source.func_values = source.func_args.size();
    }
}

// From after the `(` to after the `)`
bool read_args_in_parens(Cursor& c, bool pwl, string_view element, Source& source,
                         Failure& failure) {
    std::size_t len = arguments_len(c.rest());
    if (len == kNotFound) {
        return failure.set(messages::bad_source(
            element, "the `(` of its transient function does not close on its logical line"));
    }
    Cursor inside = c;
    inside.text = c.text.substr(0, c.offset + len);
    read_args_inside(inside, pwl, source);
    c.skip_lines(len + 1);
    return true;
}

// The values up to the next keyword or `key=value`, spaces or commas between
// them. The values of a PWL end at its `R`, and can be absent before
// `PWLFILE=`.
bool read_args_without_parens(Cursor& c, bool pwl, string_view element,
                              Source& source, Failure& failure) {
    auto read_value_argument = [&](Value& out) {
        Cursor at = c;
        if (!read_argument(at, out) || is_repeat(pwl, text_at(c, out.written()))) return false;
        c = at;
        return true;
    };
    Value arg;
    if (!read_value_argument(arg)) {
        Cursor at = c;
        Span word;
        bool has_word = read_after_sep(at, [&](Cursor& w) { return read_name(w, word); });
        if (pwl && has_word && equals_ignore_case(text_at(c, word), "pwlfile")) return true;
        return failure.set(
            messages::bad_source(element, "its transient function has no arguments"));
    }
    do {
        source.func_args.push_back(arg);
    } while (read_value_argument(arg));
    source.func_values = source.func_args.size();
    return true;
}

// The arguments of a transient function, after its name: `PULSE(0,1,0,1n)`,
// `SIN (0 1 1meg)`, `PULSE 0 1 0 1n`
bool read_function_args(Cursor& c, bool pwl, string_view element,
                        Source& source, Failure& failure) {
    Cursor at = c;
    skip_optional_sep(at);
    if (!at.eat('(')) return read_args_without_parens(c, pwl, element, source, failure);
    if (!read_args_in_parens(at, pwl, element, source, failure)) return false;
    c = at;
    return true;
}

// What follows the nodes
bool read_values(Cursor& c, string_view element, Source& source, Failure& failure) {
    auto bad = [&](string_view what) { return failure.set(messages::bad_source(element, what)); };
    constexpr string_view kFunctionBeforeDc =
        "a transient function comes before `DC`, so HSPICE reads that `dc` as a parameter "
        "name and rejects the line. Write `DC` first";
    constexpr string_view kNoRfNumber = "its `HB`, `HBAC` or `SNAC` has no number after it";
    constexpr string_view kNoPhase = "the `,` after the AC magnitude has no AC phase after it";

    bool after_pwl = false; // `R` is the repeat of the PWL
    std::size_t items = 0;
    for (;; ++items) {
        KeyValue kv;
        Value value;
        Span word;
        if (read_after_sep(c, [&](Cursor& at) { return read_key_item(at, kv); })) {
            string_view key = text_at(c, kv.key);
            if (equals_ignore_case(key, "dc")) {
                if (source.func_name.is_set()) return bad(kFunctionBeforeDc);
                source.dc = kv.value;
            } else if (equals_ignore_case(key, "ac")) {
                source.ac_mag = kv.value;
                if (!read_ac_phase(c, after_pwl, source.ac_phase)) return bad(kNoPhase);
            } else {
                source.params.push_back(kv);
                if (is_rf_word(key)) read_rf_numbers(c, kv.key, source.params);
            }
        } else if (read_after_sep(c,
                                  [&](Cursor& at) { return read_keyword(at, after_pwl, word); })) {
            string_view keyword = text_at(c, word);
            if (equals_ignore_case(keyword, "r")) {
                source.params.push_back(read_repeat(c, word));
            } else if (equals_ignore_case(keyword, "dc")) {
                if (source.func_name.is_set()) return bad(kFunctionBeforeDc);
                if (!read_operand(c, source.dc)) return bad("`DC` has no value after it");
            } else if (equals_ignore_case(keyword, "ac")) {
                if (!read_operand(c, source.ac_mag)) return bad("`AC` has no magnitude after it");
                if (!read_ac_phase(c, after_pwl, source.ac_phase)) return bad(kNoPhase);
            } else if (!is_source_function(keyword)) {
                if (!read_rf_numbers(c, word, source.params)) return bad(kNoRfNumber);
            } else {
                if (source.func_name.is_set()) return bad("two transient functions. Write one");
                after_pwl = is_pwl_function(keyword);
                if (read_function_args(c, after_pwl, element, source, failure)) {
                    source.func_name = word;
                    continue;
                }
                // A function name with no arguments, alone: a parameter as the
                // value (`V1 a 0 exp`)
                Cursor next;
                if (items > 0 || !statement_ends(c, next)) return false;
                source.dc = Value::expr(word);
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

} // namespace

bool read_voltage_source(Cursor& c, Source& v, Failure& failure) {
    return read_two_nodes(c, v.n1, v.n2, failure) && read_values(c, "a voltage source", v, failure);
}

bool read_current_source(Cursor& c, Source& i, Failure& failure) {
    return read_two_nodes(c, i.n1, i.n2, failure) && read_values(c, "a current source", i, failure);
}

// The words before the first keyword or key are nodes, also a number (deck `port_plain_value`).
bool read_port(Cursor& c, Source& p, Failure& failure) {
    if (!read_two_nodes(c, p.n1, p.n2, failure)) return false;
    Span node;
    while (read_after_sep(c, [&](Cursor& at) {
        return read_name(at, node) && !eq_follows(at) && !is_keyword(text_at(at, node)) &&
               !is_rf_keyword(at, text_at(at, node));
    })) {
        p.more_nodes.push_back(node);
    }
    const std::size_t nodes = 2 + p.more_nodes.size();
    if (nodes == 4 || nodes > 5) {
        return failure.set(messages::node_count("a port", "2, 3 or 5", nodes));
    }
    return read_values(c, "a port", p, failure);
}

} // namespace spice
