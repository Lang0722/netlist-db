// The forms that the parser keeps and HSPICE rejects or warns about.
#include "parse/kept_forms.h"

#include "messages.h"
#include "scan/number.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace spice {

namespace {

using std::string_view;

// One number with at most one scale factor or unit, and nothing else
bool exact_number(string_view text, double& value) {
    ScannedNumber number;
    if (!scan_number(text, number) || !number.exact || number.len != text.size()) return false;
    value = number.value;
    return true;
}

// A `.param` function with no arguments: HSPICE P-2019.06 gives a syntax
// error at the empty `()` (golden `func_zero_args`).
void function_checks(string_view text, const ParamFunction& function,
                     std::vector<Diagnostic>& out) {
    if (!function.args.empty()) return;
    Diagnostic d = messages::func_no_args(text_of(text, function.name));
    d.at = function.name;
    out.push_back(std::move(d));
}

// HSPICE warns on an odd number of PWL values (golden `pwl_r_param_last`),
// and drops a repeat time `R` (the last one counts) that is not before the
// last time point (golden `pwl_repeat_key_only`, `pwl_repeat_key_mid`);
// checked only where both are numbers as written.
void pwl_checks(string_view text, const Source& source, std::vector<Diagnostic>& out) {
    if (!source.func_name.is_set() || !equals_ignore_case(text_of(text, source.func_name), "pwl")) {
        return;
    }
    // The values end at a repeat flag `R` (golden `pwl_repeat`,
    // `pwl_r_param_last`) or a key (`td=1n`)
    auto word = [&](std::size_t k) { return text_of(text, source.func_args[k].text); };
    auto ends_values = [](string_view w) {
        return equals_ignore_case(w, "r") ||
               (!w.empty() && w.front() != '\'' && w.find('=') != string_view::npos);
    };
    std::size_t count = 0;
    while (count < source.func_args.size() && !ends_values(word(count))) ++count;
    const bool odd = count % 2 == 1;
    if (odd) {
        Diagnostic d = messages::pwl_odd_values(count, word(count - 1));
        d.at = source.func_name;
        out.push_back(std::move(d));
    }
    const KeyValue* repeat = nullptr;
    for (const KeyValue& param : source.params) {
        if (equals_ignore_case(text_of(text, param.key), "r")) repeat = &param;
    }
    if (repeat == nullptr || count < (odd ? 1u : 2u)) return;
    const string_view last_time = word(count - (odd ? 1 : 2));
    const Value& value = repeat->value;
    double r = value.is_number() ? value.as_number() : 0;
    double last = 0;
    bool r_is_number = value.is_number() ||
                       (value.is_expr() && exact_number(text_of(text, value.text()), r));
    if (!r_is_number || !exact_number(last_time, last) || !(r >= last)) return;
    Diagnostic d = messages::pwl_repeat_dropped(exp_text(r), last_time);
    d.at = source.func_name;
    out.push_back(std::move(d));
}

} // namespace

void kept_form_diagnostics(string_view file_text, const Scope& scope, std::size_t first,
                           std::vector<Diagnostic>& out) {
    for (std::size_t k = first; k < scope.order.size(); ++k) {
        const Record record = scope.order[k];
        switch (record.kind) {
        case RecordKind::ParamFunction:
            function_checks(file_text, scope.param_functions[record.index], out);
            break;
        case RecordKind::VoltageSource:
            pwl_checks(file_text, scope.voltage_sources[record.index], out);
            break;
        case RecordKind::CurrentSource:
            pwl_checks(file_text, scope.current_sources[record.index], out);
            break;
        default: break;
        }
    }
}

} // namespace spice
