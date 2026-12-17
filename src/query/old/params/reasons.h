// The reasons that a value has none, and the caveats on a value, shared
// by the resolver and its clients. The wording is part of the answers.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/old/model.h"

namespace spice::query::old::reasons {

// ------------------------------------------------------------ the limits

// Past kMaxDepth or kMaxHeight, past kMaxEvals, and why a creation-order
// walk was not done: past kMaxSticky, or the hierarchy was not analysed.
// The texts name the numbers of budget.h.
extern const char* const kTooDeep;
extern const char* const kTooMuch;
extern const char* const kTooLarge;
extern const char* const kNotAnalysed;

// ------------------------------------------------------------- no value

std::string undefined(const Database& db, std::string_view name);
std::string not_visible(std::string_view name);
// A value that is not a finite number
extern const char* const kOutOfRange;
// A text with a `{` or a `}`
extern const char* const kBraces;
// A text with a `$` inside quotes (see `one_line`, which keeps it there)
extern const char* const kDollar;
// A text with a line that HSPICE does not join to it (see `one_line`,
// which keeps it on a line of its own)
extern const char* const kCommentLine;
// In an element expression or a `.model` card
std::string statistical_direct(std::string_view function);
// An X-line override of `name` that uses `name` itself where no scope
// above the new instance defines it
std::string override_self(std::string_view name);
std::string cycle(const std::vector<std::string>& names);
std::string calls_itself(std::string_view name);
// A parameter with neither a number nor a text
extern const char* const kNoValue;
std::string number_out_of_range(std::string_view text);
// `text` as `cut_for_reason` shows it
std::string unreadable(std::string_view text, std::string_view error);
std::string arity(std::string_view name, std::size_t takes, std::size_t got);

// ------------------------------------------- the choice of a function

enum class FuncKind : std::uint8_t { Param, Builtin };

// A call that keeps the top-level `name` by the creation-order rule:
// `first` (an instance `what`) found no `name` above it, where the
// nearest one of this instance is that of `near_path`.
std::string sticky_top(std::string_view name, std::string_view near_path, std::string_view what,
                       std::string_view first);
// A call whose creation-order rule was not checked, for `why`
std::string sticky_unchecked(std::string_view name, std::string_view near_path,
                             std::string_view what, std::string_view why);
// A call of the name of a built-in whose first instance was not found,
// for `why`; the answer uses a function of the kind `kind`.
std::string shadow_unchecked(std::string_view name, std::string_view what, FuncKind kind,
                             std::string_view why);
// A call of the name of a built-in whose first instance with no `.param`
// function was not found, for `why`
std::string shadow_order_unchecked(std::string_view name, std::string_view what,
                                   std::string_view why);
// A call that uses a `.param` function where `later`, an instance created
// after this one, finds none
std::string shadow_later_rejects(std::string_view name, std::string_view what,
                                 std::string_view later);
// A call that uses a `.param` function, where the later instances were
// not checked, for `why`
std::string shadow_later_unchecked(std::string_view name, std::string_view what,
                                   std::string_view why);
// A call that uses the built-in, where the `.param` function of
// `near_path` is visible, because `first`, created first, used the
// built-in
std::string shadow_first_builtin(std::string_view name, std::string_view near_path,
                                 std::string_view what, std::string_view first);
// A call when `first` used a `.param` function and `none`, created after
// it and before this one, found none
std::string shadow_rejects(std::string_view name, std::string_view what, std::string_view first,
                           std::string_view none);
// A call that finds no `.param` function where `first`, created before
// it, used one
std::string shadow_none_here(std::string_view name, std::string_view what,
                             std::string_view first);

// -------------------------------------------------------------- caveats

std::string param_altered(std::string_view name, std::uint32_t alter, std::string_view at);
std::string func_altered(std::string_view name, std::uint32_t alter, std::string_view at);
std::string statistical_nominal(std::string_view function);
// `asin` or `acos` with an argument out of -1 to 1, read as 0
std::string reset_to_zero(std::string_view function, double argument);
// `time` or `hertz` read as 0
std::string reads_zero(std::string_view name);
// An X-line override of `name` that `what` (`text` at `at`) beats under
// GLOBAL, so that `used` (see `shadow_used`); `path` is the instance
std::string override_shadowed(std::string_view what, std::string_view name, std::string_view text,
                              std::string_view at, std::string_view used, std::string_view path);
// What the instance uses in place of a shadowed override of `name`: the
// value `value`, or none for the reason `why`
std::string shadow_used(std::string_view name, bool has_value, double value,
                        std::string_view why);
std::string m_not_positive(std::string_view path, std::string_view text, double value);
// A source with no DC value, valued by its function at t=0
std::string source_t0(std::string_view function);

// ---------------------------------------------------------- temperature

// A text that uses `temper`, with and without a value
std::string uses_temper(double value, std::string_view source);
extern const char* const kUsesTemperUnresolved;
// Where the temperature comes from
std::string temper_from_temp(std::string_view at);
std::string temper_from_tnom(std::string_view at);
extern const char* const kTemperDefault;
// In a chain
extern const char* const kTemperDefaultStep;
// A `.temp` value that uses `temper`
extern const char* const kTempUsesTemper;
// A deck with more than one temperature, the first at `at`
std::string more_temperatures(std::string_view at);

} // namespace spice::query::old::reasons
