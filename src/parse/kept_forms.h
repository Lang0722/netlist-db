// The forms that the parser reads as written but HSPICE rejects or warns
// about: a `.param` function with no arguments, a `.data` block whose rows are not
// complete, a PWL with an odd number of values, a PWL repeat time that is not
// before its last time point.
#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

#include "spice/diagnostic.h"
#include "spice/tree.h"

namespace spice {

// The diagnostics of a `.param` function, of a `.data` block, and of a V or I line,
// with `at` set and at `pos` (the statement).
void function_checks(std::string_view file_text, const ParamFunction& function, Pos pos,
                     std::vector<Diagnostic>& out);
void data_checks(std::string_view file_text, const Data& data, Pos pos,
                 std::vector<Diagnostic>& out);
void pwl_checks(std::string_view file_text, const Source& source, Pos pos,
                std::vector<Diagnostic>& out);

// Adds to `scope` the diagnostics of its `record`, of the statement at
// `pos`. Inline: it runs on every statement.
inline void kept_form_diagnostics(std::string_view file_text, Scope& scope, Record record,
                                  Pos pos) {
    switch (record.kind) {
    case RecordKind::ParamFunction:
        function_checks(file_text, scope.param_functions[record.index], pos, scope.diagnostics);
        break;
    case RecordKind::Data:
        data_checks(file_text, scope.data[record.index], pos, scope.diagnostics);
        break;
    case RecordKind::VoltageSource:
        pwl_checks(file_text, scope.voltage_sources[record.index], pos, scope.diagnostics);
        break;
    case RecordKind::CurrentSource:
        pwl_checks(file_text, scope.current_sources[record.index], pos, scope.diagnostics);
        break;
    default: break;
    }
}

} // namespace spice
