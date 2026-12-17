// How the answers of the resolution of parameters write numbers and texts.
#pragma once

#include <string>
#include <string_view>

namespace spice::query::old {

// A number for a caveat: 7 significant digits at most, in plain form from
// 0.001 to below 1e7 (`2`, `1500`, `0.0015`), else with an exponent
// (`1.4e-12`, `1e-6`).
std::string short_number(double x);

// `message` with each number word of more than 12 characters written as
// `short_number` does (309 digits give `1e308`).
std::string short_numbers(std::string_view message);

// `text` for a reason: at most 120 characters, then `…`.
std::string cut_for_reason(std::string_view text);

} // namespace spice::query::old
