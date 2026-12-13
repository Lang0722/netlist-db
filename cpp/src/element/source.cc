// V and I lines: two nodes, then the source: a DC value, an AC magnitude
// and phase, one transient function with its arguments, and `key=value`
// parameters.
//
//     V1 a 0 1.8
//     V1 a 0 DC 1.8 AC 1 90
//     V1 a 0 DC=1.8 AC=1,90
//     V1 a 0 PULSE(0 1 0 1n 1n 5n 10n)
//     V1 a 0 PWL 0 0 1n 1 R TD=1n
//
// Each part is optional, and a line with no part is a 0 V (0 A) source.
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
    for (string_view f : {"pulse", "sin", "exp", "pwl", "sffm", "am", "pat", "lfsr"}) {
        if (equals_ignore_case(word, f)) return true;
    }
    return false;
}

// Whether `word` is a keyword of a V or I line: `DC`, `AC` or the name of
// a transient function.
bool is_keyword(string_view word) {
    return equals_ignore_case(word, "dc") || equals_ignore_case(word, "ac") ||
           is_function_name(word);
}

// A value that is not a keyword. A function call written with no space in
// it (`SIN(0,1,1meg)`) is one word, so its name before the `(` is tested:
// such a word is the function, never a value.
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

// A value after its separator that is not the key of a `key=value`
// parameter.
bool read_operand(Cursor& c, TextValue& out) {
    Cursor at = c;
    if (!read_after_sep(at, [&](Cursor& value) { return read_source_value(value, out); })) {
        return false;
    }
    if (eq_follows(at)) return false;
    c = at;
    return true;
}

// A `,` after spaces.
bool read_comma(Cursor& c) {
    Cursor at = c;
    skip_spaces(at);
    if (!at.eat(',')) return false;
    c = at;
    return true;
}

// The value after a `,`: commas are delimiters too, as in `AC=1,90` and
// `PWL 0n 0, 4n 0, 4.05n 5`.
bool read_operand_after_comma(Cursor& c, TextValue& out) {
    if (read_operand(c, out)) return true;
    Cursor at = c;
    skip_spaces(at);
    if (!read_source_value(at, out)) return false;
    c = at;
    return true;
}

// Whether `text`, the arguments of a function, has a `{` or a `}` outside
// its comments (`$ ...`, and `*` lines between `+` lines).
bool has_braces(string_view text) {
    bool first_line = true;
    while (!text.empty()) {
        string_view line = text.substr(0, line_len(text));
        text.remove_prefix(line.size() < text.size() ? line.size() + 1 : line.size());
        bool comment_line = !first_line && starts_with(trim_start(line), '*');
        first_line = false;
        if (comment_line) continue;
        line = line.substr(0, line.find('$'));
        if (line.find_first_of("{}") != kNotFound) return true;
    }
    return false;
}

// The length of the arguments at the start of `s` (after the `(` of a
// function), up to the `)` that closes the function. Parentheses nest, and
// a `'...'` expression or a comment does not count. A `'...'` expression
// can go on on a `+` line. kNotFound when the function does not close on
// its statement.
std::size_t arguments_len(string_view s) {
    std::size_t depth = 1;
    bool in_quotes = false;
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
            k += line_len(s.substr(k)); // a comment up to the end of the line
            continue;
        } else if (ch == '\n') {
            // The next line that is not blank and not a comment line must
            // be a `+` line; inside quotes too.
            std::size_t next = plus_line_after(s.substr(k));
            if (next == kNotFound) return kNotFound;
            k += next;
            continue;
        }
        ++k;
    }
    return kNotFound;
}

// Reads the source of a V or I line, item by item.
class SourceReader {
public:
    SourceReader(const Cursor& line, string_view element, Source& source, Failure& failure)
        : line_(line), element_(element), source_(source), failure_(failure) {}

    // The source after the nodes of the line.
    bool read(Cursor& c) {
        for (;; ++items_) {
            KeyValue kv;
            TextValue value;
            Span word;
            if (read_after_sep(c, [&](Cursor& at) { return read_key_item(at, kv, value); })) {
                if (!take_key_item(c, kv, value)) return false;
            } else if (read_after_sep(c, [&](Cursor& at) { return read_keyword(at, word); })) {
                if (!take_keyword(c, word)) return false;
            } else if (items_ == 0 && read_operand(c, value)) {
                source_.dc = value; // a value with no keyword, as the first item
            } else {
                break;
            }
        }
        Cursor next;
        if (items_ == 0 && !statement_ends(c, next)) return no_value(c, element_, "dc", failure_);
        return true;
    }

private:
    string_view text(Span span) const { return text_at(line_, span); }
    bool bad(string_view what) { return failure_.set(messages::bad_source(element_, what)); }
    bool function_before_dc() {
        return bad("a transient function comes before `DC`, so HSPICE reads that `dc` as a "
                   "parameter name and rejects the line. Write `DC` first");
    }

    // `key=value`, with the text of the value.
    bool read_key_item(Cursor& c, KeyValue& kv, TextValue& value) {
        Cursor at = c;
        if (!read_name(at, kv.key)) return false;
        if (!read_equal(at, [&](Cursor& v) { return read_text_group_value(v, value); })) {
            return false;
        }
        kv.value = value.value;
        c = at;
        return true;
    }

    // A keyword: `DC`, `AC`, the name of a function, or the repeat flag
    // `R` after a PWL function.
    bool read_keyword(Cursor& c, Span& word) {
        Cursor at = c;
        if (!read_name(at, word)) return false;
        if (!is_keyword(text_at(c, word)) && !is_repeat_flag(text_at(c, word))) return false;
        c = at;
        return true;
    }

    bool is_repeat_flag(string_view word) const {
        return repeat_ && equals_ignore_case(word, "r");
    }

    // The item `key=value` (`DC=1`, `AC=1,90`, `TD=1n`), read up to `c`.
    bool take_key_item(Cursor& c, const KeyValue& kv, const TextValue& value) {
        string_view key = text(kv.key);
        if (equals_ignore_case(key, "dc")) {
            if (source_.func_name.is_set()) return function_before_dc();
            source_.dc = value;
            return true;
        }
        if (equals_ignore_case(key, "ac")) {
            source_.ac_mag = value;
            return read_ac_phase(c);
        }
        source_.params.push_back(kv);
        return true;
    }

    // The item of the keyword `word`, which ends at `c`.
    bool take_keyword(Cursor& c, Span word) {
        string_view keyword = text(word);
        if (equals_ignore_case(keyword, "r")) {
            // The repeat flag: the repeat time is 0, as for `R=0`.
            source_.params.push_back(KeyValue{word, Value::number(0.0)});
            repeat_ = false;
            return true;
        }
        if (equals_ignore_case(keyword, "dc")) {
            if (source_.func_name.is_set()) return function_before_dc();
            if (!read_operand(c, source_.dc)) return bad("`DC` has no value after it");
            return true;
        }
        if (equals_ignore_case(keyword, "ac")) {
            if (!read_operand(c, source_.ac_mag)) return bad("`AC` has no magnitude after it");
            return read_ac_phase(c);
        }
        return take_function(c, word);
    }

    // The AC phase after the AC magnitude, when there is one: a value
    // after spaces (`AC 1 90`) or after a comma (`AC=1,90`). After a PWL
    // function with no repeat flag yet, a bare `R` is that flag, never the
    // phase.
    bool read_ac_phase(Cursor& c) {
        source_.ac_phase = TextValue();
        Cursor at = c;
        TextValue phase;
        if (read_comma(at)) {
            if (!read_operand_after_comma(at, phase) || is_repeat_flag(text(phase.text))) {
                return bad("the `,` after the AC magnitude has no AC phase after it");
            }
        } else if (!read_operand(at, phase) || is_repeat_flag(text(phase.text))) {
            return true; // no phase
        }
        source_.ac_phase = phase;
        c = at;
        return true;
    }

    // The transient function `name` and its arguments, which start at `c`.
    bool take_function(Cursor& c, Span name) {
        if (source_.func_name.is_set()) return bad("two transient functions. Write one");
        repeat_ = equals_ignore_case(text(name), "pwl");
        const Cursor after_name = c;
        Span args;
        if (!read_function_args(c, args)) {
            // Not a function after all: a parameter named `exp` as the
            // value of the line.
            Cursor next;
            if (items_ == 0 && statement_ends(after_name, next)) {
                source_.dc = TextValue{name, Value::expr(name)};
                c = after_name;
                return true;
            }
            return false;
        }
        source_.func_name = name;
        source_.func_args = args;
        return true;
    }

    // The arguments of a function, after its name: the text between the
    // parentheses (`PULSE(0,1,0,1n)`, `SIN (0 1 1meg)`), or the values up
    // to the next keyword or `key=value` (`PULSE 0 1 0 1n`).
    bool read_function_args(Cursor& c, Span& args) {
        Cursor at = c;
        skip_optional_sep(at);
        if (at.eat('(')) {
            if (!read_args_in_parens(at, args)) return false;
            c = at;
            return true;
        }
        return read_args_without_parens(c, args);
    }

    // `c` is after the `(`. Moves after the `)`.
    bool read_args_in_parens(Cursor& c, Span& args) {
        std::size_t len = arguments_len(c.rest);
        if (len == kNotFound) {
            return bad("the `(` of its transient function does not close on its logical line");
        }
        // The arguments, without the spaces and `+` markers around them
        Cursor inside = c;
        inside.rest = inside.rest.substr(0, len);
        skip_optional_sep(inside);
        string_view text = inside.rest;
        while (!text.empty() && is_space(text.back())) text.remove_suffix(1);
        if (has_braces(text)) {
            return bad("`{...}` in the arguments of its transient function: HSPICE rejects `{` "
                       "and `}`, also inside quotes. Write the expression in quotes without "
                       "braces, `'...'`");
        }
        args = span_at(inside, text.size());
        c.skip_lines(len + 1);
        return true;
    }

    // One argument without parentheses. The values of a PWL end at a bare
    // `R`: it is the repeat flag, not an argument.
    bool read_argument(Cursor& c, TextValue& out) {
        Cursor at = c;
        bool found = read_comma(at) ? read_operand_after_comma(at, out) : read_operand(at, out);
        if (!found || is_repeat_flag(text(out.text))) return false;
        c = at;
        return true;
    }

    bool read_args_without_parens(Cursor& c, Span& args) {
        TextValue first;
        if (!read_argument(c, first)) {
            // The values of a PWL can be absent before `PWLFILE=`.
            Cursor at = c;
            Span word;
            bool has_word = read_after_sep(at, [&](Cursor& w) { return read_name(w, word); });
            if (repeat_ && has_word && equals_ignore_case(text(word), "pwlfile")) {
                args = span_at(c, 0);
                return true;
            }
            return bad("its transient function has no arguments");
        }
        std::size_t end = first.text.end();
        TextValue next;
        while (read_argument(c, next)) end = next.text.end();
        args = Span(first.text.start, end, first.text.line);
        return true;
    }

    const Cursor& line_;
    string_view element_; // names the element in an error
    Source& source_;
    Failure& failure_;
    std::size_t items_ = 0; // the number of items read
    // A bare `R` can come after a PWL function, once.
    bool repeat_ = false;
};

} // namespace

bool read_source(const Cursor& line, Cursor& c, string_view element, Source& source,
                 Failure& failure) {
    if (!read_two_nodes(c, source.n1, source.n2)) return failure.syntax(c);
    SourceReader reader(line, element, source, failure);
    return reader.read(c);
}

} // namespace spice
