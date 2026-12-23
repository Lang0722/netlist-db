// The names in the comments are decks of scripts/hspice_kit/outputs.
#include "parse/outputs.h"

#include <algorithm>
#include <string>
#include <utility>

#include "messages.h"
#include "scan/items.h"
#include "scan/lines.h"
#include "scan/separators.h"
#include "scan/values.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// ----------------------------------------------------------------- words

// Spaces, commas and `+` lines, or nothing. (A `+` on the line itself is no separator:
// `v(a)+v(b)`.)
void skip_separators(Cursor& c) {
    do {
        skip_spaces(c);
    } while (c.eat(',') || (!c.starts_with('+') && read_continuation(c)));
}

bool at_quote(const Cursor& c) { return c.starts_with('\'') || c.starts_with('"'); }

// In quotes or not: `'m1'` is `m1` (`meas_names`)
bool read_any_name(Cursor& c, Span& name) {
    Cursor at = c;
    Span found;
    if (!read_quoted(at, '\'', found) && !read_quoted(at, '"', found) && !read_name(at, found)) {
        return false;
    }
    if (found.len == 0 || has_braces(text_at(at, found))) return false;
    name = found;
    c = at;
    return true;
}

bool read_equal_sign(Cursor& c) {
    return read_equal(c, [](Cursor&) { return true; });
}

// The first word of a line, when it is one of `words`
void read_analysis_word(Cursor& c, std::initializer_list<string_view> words, Span& analysis) {
    Cursor at = c;
    Span word;
    skip_separators(at);
    if (!read_key(at, word) || !is_one_of(text_at(at, word), words)) return;
    analysis = word;
    c = at;
}

// ------------------------------------------------------------- variables

// In parentheses a `*` starts no comment: `v(*)`, `i(*.r1)`
bool read_output_name(Cursor& c, Span& name) {
    if (at_quote(c)) return read_any_name(c, name);
    Cursor at = c;
    while (at.eat('*')) {
    }
    Span rest;
    (void)read_name(at, rest);
    if (at.offset == c.offset) return false;
    name = span_between(c, at);
    c = at;
    return true;
}

// `(a, b)`: one name at least
bool read_output_names(Cursor& c, std::vector<Span>& names) {
    Cursor at = c;
    skip_optional_sep(at);
    if (!at.eat('(')) return false;
    std::vector<Span> found;
    for (;;) {
        skip_separators(at);
        if (at.eat(')')) break;
        if (!read_output_name(at, found.emplace_back())) return false;
    }
    if (found.empty()) return false;
    names = std::move(found);
    c = at;
    return true;
}

// `('v(a)*2')`, or a name with no quotes: `(k)` (`out_forms`)
bool read_expression(Cursor& c, Value& expression) {
    Cursor at = c;
    skip_optional_sep(at);
    if (!at.eat('(')) return false;
    skip_optional_sep(at);
    Value found;
    Span name;
    if (at_quote(at)) {
        if (!read_value(at, found)) return false;
    } else {
        if (!read_name(at, name)) return false;
        found = Value::expr(name);
    }
    skip_optional_sep(at);
    if (!at.eat(')')) return false;
    expression = found;
    c = at;
    return true;
}

// The parentheses after the function of `variable`
bool read_arguments(Cursor& c, OutputVariable& variable) {
    const string_view function = text_at(c, variable.function);
    if (is_one_of(function, {"par", "deriv", "integ"})) {
        return read_expression(c, variable.expression);
    }
    if (key_run_len(function) != function.size()) {
        // `v(a)+v(b)` does not read, and `|v(a)|` is a word (`out_sum`, `out_bars`)
        return function.find_first_of("+-*/") == kNotFound;
    }
    if (equals_ignore_case(function, "power")) return true; // what follows are limits
    return read_output_names(c, variable.names) &&
           (variable.names.size() == 1 || !equals_ignore_case(function, "i")); // (`out_i_two`)
}

// `v(a,b)`, `par('v(a)*2')`, `'v(a)*2'`, or a word alone: `power`, `v1#branch`. The label of
// `variable` stays.
bool read_variable(Cursor& c, OutputVariable& variable) {
    Cursor at = c;
    OutputVariable v;
    v.label = variable.label;
    if (at_quote(at)) {
        if (!read_value(at, v.expression)) return false;
    } else {
        if (!read_name(at, v.function)) return false;
        Cursor group = at;
        skip_optional_sep(group);
        if (group.starts_with('(') && !read_arguments(at, v)) return false;
    }
    variable = std::move(v);
    c = at;
    return true;
}

bool is_word_alone(const OutputVariable& variable) {
    return variable.names.empty() && !variable.expression.is_set();
}

// --------------------------------------------------------------- outputs

// A word that is an output: `power`, or one of an `.ac` or a `.noise` (`out_ac_words`,
// `out_analysis_words`). `v1#branch` is not one.
bool is_output_word(string_view word) {
    if (is_one_of(word, {"power", "hertz", "onoise", "inoise", "rn", "y", "zin", "zin1", "zout",
                         "yin", "yout", "hd2", "hd3", "sim2", "dim2", "dim3", "sp", "hbfd", "sntd",
                         "sens", "stat"})) {
        return true;
    }
    return word.size() == 3 && is_one_of(word.substr(0, 1), {"s", "y", "z", "h"}) &&
           is_ascii_digit(word[1]) && is_ascii_digit(word[2]); // `s11`
}

// A function that needs a name: `v1`, `idb`, `lx7` (`out_dc_v1`)
bool is_function_word(string_view word) {
    if (is_one_of(word, {"vm", "vp", "vr", "vi", "vt", "vdb", "im", "ip", "ir", "ii", "idb", "isub",
                         "deriv", "integ"})) {
        return true;
    }
    const std::size_t letters = starts_with_ignore_case(word, "l") ? 2 : 1;
    const string_view digits = word.substr(std::min(letters, word.size()));
    return is_one_of(word.substr(0, letters), {"v", "i", "lx", "lv"}) &&
           std::all_of(digits.begin(), digits.end(), is_ascii_digit);
}

// What says nothing: the limits of a `.plot`, `(0,5)`, a number, `level=1` and `filter='x*'` for
// a wildcard, and a quote with nothing after it (`out_says_nothing`; `quote_open_print` of
// scripts/hspice_kit/choices)
bool skip_no_output(Cursor& c) {
    Cursor at = c;
    std::vector<Span> words;
    double number = 0;
    KeyValue kv;
    if (read_output_names(at, words)) {
        // limits
    } else if (at_quote(at)) {
        Cursor next;
        at.skip(1);
        if (!statement_ends(at, next)) return false;
    } else if (read_number(at, number)) {
        if (!at.at_end() && !starts_with_any(at.rest(), " \t\r\n,(")) return false; // `2*v(a)`
    } else if (!read_key_value(at, kv) || !is_one_of(text_at(at, kv.key), {"level", "filter"})) {
        return false;
    }
    c = at;
    return true;
}

// `y=` before an output
void read_label(Cursor& c, Span& label) {
    Cursor at = c;
    Span name;
    if (!read_any_name(at, name) || !read_equal_sign(at)) return;
    label = name;
    c = at;
}

// `-i(v1)` is an expression (`out_forms`), and `+i(v1)` and `2*i(v1)` do not read
bool read_negated(Cursor& c, OutputVariable& variable) {
    Cursor at = c;
    OutputVariable negated;
    if (!at.eat('-') || !read_variable(at, negated) || negated.names.empty()) return false;
    variable.expression = Value::expr(span_between(c, at));
    c = at;
    return true;
}

// -------------------------------------------------------------- measures

struct PartWord {
    string_view word;
    MeasurePart::Kind kind;
};

constexpr PartWord kPartWords[] = {
    {"trig", MeasurePart::Kind::Trig},      {"targ", MeasurePart::Kind::Targ},
    {"find", MeasurePart::Kind::Find},      {"when", MeasurePart::Kind::When},
    {"deriv", MeasurePart::Kind::Deriv},    {"derivative", MeasurePart::Kind::Deriv},
    {"avg", MeasurePart::Kind::Avg},        {"em_avg", MeasurePart::Kind::EmAvg},
    {"integ", MeasurePart::Kind::Integ},    {"integral", MeasurePart::Kind::Integ},
    {"min", MeasurePart::Kind::Min},        {"max", MeasurePart::Kind::Max},
    {"pp", MeasurePart::Kind::Pp},          {"rms", MeasurePart::Kind::Rms},
    {"err", MeasurePart::Kind::Err1},       {"err1", MeasurePart::Kind::Err1},
    {"err2", MeasurePart::Kind::Err2},      {"err3", MeasurePart::Kind::Err3},
    {"param", MeasurePart::Kind::Param},
};

bool read_part_word(Cursor& c, Span& word, MeasurePart::Kind& kind) {
    Cursor at = c;
    skip_separators(at);
    if (!read_key(at, word)) return false;
    for (const PartWord& known : kPartWords) {
        if (!equals_ignore_case(text_at(at, word), known.word)) continue;
        kind = known.kind;
        c = at;
        return true;
    }
    return false;
}

// `val=0.5`, also with no `=`, or `reverse` (`meas_forms`)
bool read_measure_key(Cursor& c, KeyValue& kv) {
    Cursor at = c;
    KeyValue found;
    skip_separators(at);
    if (!read_key(at, found.key)) return false;
    const string_view key = text_at(at, found.key);
    const auto read = [&](Cursor& value) { return read_assigned_value(value, found.value); };
    if (equals_ignore_case(key, "print")) {
        if (!read_equal(at, read)) return false; // (`meas_print_word`)
    } else if (!equals_ignore_case(key, "reverse")) {
        if (!is_one_of(key, {"at", "val", "td", "from", "to", "rise", "fall", "cross", "goal",
                             "minval", "weight", "ymin", "ymax", "ignor"}) ||
            (!read_equal(at, read) && !read_after_sep(at, read))) {
            return false;
        }
    }
    kv = found;
    c = at;
    return true;
}

// A variable of a measure. A word that is a key is not one. A digit right after a `*` is an
// error, while a `*` before a letter starts a comment (`meas_star_number`, `meas_star_two`).
bool read_measured(Cursor& c, std::vector<OutputVariable>& variables) {
    Cursor at = c;
    skip_separators(at);
    Cursor key = at;
    KeyValue kv;
    OutputVariable v;
    if (read_measure_key(key, kv) || !read_variable(at, v)) return false;
    if (at.starts_with('*') && is_ascii_digit(at.peek(1))) return false;
    variables.push_back(std::move(v));
    c = at;
    return true;
}

// `=v(b)` or `=0.5` after the variable of `when`, and of `trig` and `targ` (`meas_forms`)
void read_compared(Cursor& c, MeasurePart& part) {
    (void)read_equal(c, [&](Cursor& at) {
        Cursor after = at;
        OutputVariable v;
        if (!at_quote(at) && read_variable(after, v) && !is_word_alone(v)) {
            part.variables.push_back(std::move(v));
            at = after;
            return true;
        }
        Value value;
        if (!read_assigned_value(at, value)) return false;
        part.params.push_back(KeyValue{Span::none(), value});
        return true;
    });
}

// `after_equal`: after `result=`, where only `param('m1*2')` follows (`meas_forms`)
bool read_part(Cursor& c, bool after_equal, MeasurePart& part) {
    using Kind = MeasurePart::Kind;
    Cursor at = c;
    MeasurePart p;
    Span word;
    if (!read_part_word(at, word, p.kind) || (after_equal && p.kind != Kind::Param)) return false;
    if (p.kind == Kind::Param) {
        KeyValue equation{word, Value()};
        const auto read = [&](Cursor& value) { // (no `param=(m1*2)`: `meas_param_parens`)
            return !value.starts_with('(') && read_assigned_value(value, equation.value);
        };
        if (!(after_equal ? read_expression(at, equation.value) : read_equal(at, read))) {
            return false;
        }
        p.params.push_back(equation);
    } else if (read_measured(at, p.variables)) {
        if (p.kind == Kind::Err1 || p.kind == Kind::Err2 || p.kind == Kind::Err3) {
            (void)read_measured(at, p.variables);
        } else if (p.kind == Kind::Trig || p.kind == Kind::Targ || p.kind == Kind::When) {
            read_compared(at, p);
        }
    }
    for (KeyValue kv; read_measure_key(at, kv);) p.params.push_back(kv);
    part = std::move(p);
    c = at;
    return true;
}

bool has_key(const Cursor& c, const MeasurePart& part, string_view key) {
    return std::any_of(part.params.begin(), part.params.end(), [&](const KeyValue& kv) {
        return kv.key.is_set() && equals_ignore_case(text_at(c, kv.key), key);
    });
}

// Whether a `when` has what its variable is compared with: `v(b)`, a value after the `=`, or
// `val=` (`meas_when_no_value_rise`)
bool has_comparison(const Cursor& c, const MeasurePart& part) {
    return part.kind != MeasurePart::Kind::When || part.variables.size() == 2 ||
           (!part.params.empty() && !part.params[0].key.is_set()) || has_key(c, part, "val");
}

// `trig ... targ ...`, `find ... when ...`, `deriv ... when ...`, or one part alone. (A `trig`
// alone fails with a warning only: `meas_trig_only`.)
bool read_parts(Cursor& c, bool after_equal, std::vector<MeasurePart>& parts) {
    using Kind = MeasurePart::Kind;
    Cursor at = c;
    MeasurePart first, second;
    if (!read_part(at, after_equal, first) || first.kind == Kind::Targ) return false;
    const bool needs_when = (first.kind == Kind::Find || first.kind == Kind::Deriv) &&
                            !has_key(at, first, "at");
    const Kind wanted = needs_when ? Kind::When : Kind::Targ;
    Cursor after = at;
    const bool has_second = (needs_when || first.kind == Kind::Trig) &&
                            read_part(after, false, second) && second.kind == wanted;
    if (needs_when && !has_second) return false;
    if (!has_comparison(at, has_second ? second : first)) return false;
    parts.push_back(std::move(first));
    if (has_second) {
        parts.push_back(std::move(second));
        at = after;
    }
    c = at;
    return true;
}

// HSPICE reads no result name that starts with a digit (`meas_name_digit`)
bool read_result(Cursor& c, Span& result) {
    Cursor at = c;
    Span name;
    skip_separators(at);
    if (!read_any_name(at, name) || is_ascii_digit(text_at(at, name)[0])) return false;
    result = name;
    c = at;
    return true;
}

} // namespace

bool is_output(string_view command) {
    return is_one_of(command, {"print", "probe", "plot", "graph"});
}

bool read_output(Cursor& c, string_view command, Output& output,
                 std::vector<Diagnostic>& ignored, Failure& failure) {
    const auto ignore = [&](Diagnostic d, Span at) {
        d.at = at;
        ignored.push_back(std::move(d));
    };
    Cursor end = c;
    skip_statement(end);
    Cursor quote;
    if (find_open_quote(c, quote)) return failure.syntax(quote);
    Cursor at = c;
    read_analysis_word(at, {"dc", "ac", "tran", "op", "noise", "disto", "hb", "hbac", "hbnoise",
                            "hbosc", "hbtr", "hbtran", "hbxf", "hblsp", "hblin", "sn", "snac",
                            "snfd", "snnoise", "snxf", "snosc", "env", "phasenoise", "lstb",
                            "trannoise", "dcmatch"}, // (`out_analysis_words`)
                       output.analysis);
    skip_separators(at);
    Cursor next;
    if (!output.analysis.is_set() && statement_ends(at, next)) { // (`out_nothing_at_all`)
        ignore(messages::unread_output(command), Span::none());
    }
    std::vector<OutputVariable> variables;
    for (;;) {
        skip_separators(at);
        if (statement_ends(at, next)) break;
        if (skip_no_output(at)) continue;
        OutputVariable v;
        read_label(at, v.label);
        // HSPICE stops at `x=3` (`out_start_x3`)
        if (v.label.is_set() && is_ascii_digit(at.peek())) return failure.syntax(at);
        if (!read_variable(at, v) && !read_negated(at, v)) {
            // (`out_plot_syntax`, `out_graph_syntax`, `out_braces_plot`)
            const bool stops = is_one_of(command, {"plot", "graph"});
            const bool braces = has_braces(at.rest().substr(0, end.offset - at.offset));
            const Diagnostic in_braces = messages::value_fault(Value::Fault::Braces, !stops);
            if (stops) return braces ? failure.at_place(in_braces, at) : failure.syntax(at);
            ignore(braces ? in_braces : messages::unread_output(command), span_at(at, 0));
            variables.clear();
            break;
        }
        if (is_word_alone(v)) {
            const string_view function = text_at(at, v.function);
            if (is_function_word(function)) {
                ignore(messages::output_without_name(function), v.function);
                continue;
            }
            if (!is_output_word(function)) {
                ignore(messages::ignored_outputs(command, function), v.function);
                break;
            }
        }
        // HSPICE reads two names, and nothing after them (`out_three_nodes`)
        const Span third = v.names.size() > 2 ? v.names[2] : Span::none();
        if (third.is_set()) v.names.resize(2);
        variables.push_back(std::move(v));
        if (third.is_set()) {
            ignore(messages::ignored_outputs(command, text_at(at, third)), third);
            break;
        }
    }
    output.variables = std::move(variables);
    c = end;
    return true;
}

bool read_measure(Cursor& c, Measure& measure, Failure& failure) {
    Cursor quote;
    if (find_open_quote(c, quote)) return failure.syntax(quote);
    Cursor at = c;
    // HSPICE stops at `.meas noise` (`meas_analysis_words`, `meas_noise_word`)
    read_analysis_word(at, {"dc", "ac", "tran", "op", "dc_cont", "ac_cont", "tran_cont", "fft",
                            "lstb", "env", "hb", "hbac", "hbnoise", "hbtr", "sn", "snac", "snfd",
                            "snnoise", "phasenoise", "trannoise"},
                       measure.analysis);
    Cursor next;
    if (!read_result(at, measure.result) ||
        !read_parts(at, read_equal_sign(at), measure.parts) || !statement_ends(at, next)) {
        skip_separators(at);
        const string_view rest = at.rest();
        const string_view word = rest.substr(0, rest.find_first_of(" \t\r\n"));
        return failure.at_place(messages::unread_measure(word), at);
    }
    c = next;
    return true;
}

} // namespace spice
