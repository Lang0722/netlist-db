// The forms that the parser keeps and HSPICE rejects or warns about.
#include "parse/kept_forms.h"

#include "element/source_function.h"
#include "messages.h"
#include "scan/number.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace spice {

using std::string_view;

// Decks `reserved_*` of decks `time` and `temper` in any letter case. `freq`, `temp`,
// `hertz` and the names of functions and options are free.
void name_check(string_view text, Span name, Pos pos, std::vector<Diagnostic>& out) {
    if (name.len != 4 && name.len != 6) return; // (each parameter of each X line comes here)
    const string_view word = text_of(text, name);
    if (!equals_ignore_case(word, "time") && !equals_ignore_case(word, "temper")) return;
    Diagnostic d = messages::reserved_name(word);
    d.at = name;
    d.pos = pos;
    out.push_back(std::move(d));
}

// A `.param` function with no arguments: HSPICE P-2019.06 gives a syntax error
// at the empty `()` (deck `func_zero_args`).
void function_checks(string_view text, const ParamFunction& function, Pos pos,
                     std::vector<Diagnostic>& out) {
    if (!function.args.empty()) return;
    Diagnostic d = messages::func_no_args(text_of(text, function.name));
    d.at = function.name;
    d.pos = pos;
    out.push_back(std::move(d));
}

// HSPICE P-2019.06 rejects a row with a value too few, and a block with no rows
// (decks `data_short_row` and `data_no_rows`).
void data_checks(string_view text, const Data& data, Pos pos, std::vector<Diagnostic>& out) {
    if (!data.files.empty()) return; // the rows are in files
    const std::size_t values = data.numbers.size() + data.expressions.size();
    if (values > 0 && values % data.params.size() == 0) return;
    Diagnostic d = messages::data_rows(text_of(text, data.name), values, data.params.size());
    d.at = data.name;
    d.pos = pos;
    out.push_back(std::move(d));
}

// HSPICE warns on an odd number of PWL values (deck `pwl_r_param_last`), and
// drops a repeat time `R` (the last one counts) that is not before the last
// time point (decks `pwl_repeat_key_only`, `pwl_repeat_key_mid`); checked only
// where both are numbers as written.
void pwl_checks(string_view text, const Source& source, Pos pos, std::vector<Diagnostic>& out) {
    const string_view function = text_of(text, source.func_name);
    if (!is_pwl_function(function)) return;
    const bool value_first = equals_ignore_case(function, "pl");
    // The values end at the repeat `R` (decks `pwl_repeat`, `pwl_r_param_last`)
    // or a key (`td=1n`): Source::func_values
    auto word = [&](std::size_t k) { return text_of(text, source.func_args[k].written()); };
    const std::size_t count = source.func_values;
    const bool odd = count % 2 == 1;
    if (odd) {
        Diagnostic d = messages::pwl_odd_values(count, word(count - 1), value_first);
        d.at = source.func_name;
        d.pos = pos;
        out.push_back(std::move(d));
    }
    const KeyValue* repeat = nullptr;
    for (const auto* params : {&source.func_params, &source.params}) {
        for (const KeyValue& param : *params) {
            if (equals_ignore_case(text_of(text, param.key), "r")) repeat = &param;
        }
    }
    if (repeat == nullptr || count < (odd ? 1u : 2u)) return;
    const string_view last_time = word(count - (odd != value_first ? 1 : 2));
    const Value& value = repeat->value;
    double r = value.is_number() ? value.as_number() : 0;
    double last = 0;
    bool r_is_number = value.is_number() ||
                       (value.is_expr() && exact_number(text_of(text, value.text()), r));
    if (!r_is_number || !exact_number(last_time, last) || !(r >= last)) return;
    Diagnostic d = messages::pwl_repeat_dropped(exp_text(r), last_time);
    d.at = source.func_name;
    d.pos = pos;
    out.push_back(std::move(d));
}

} // namespace spice
