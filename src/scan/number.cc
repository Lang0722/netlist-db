#include "scan/number.h"

#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>

#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// What a scale factor or a unit does to the number before it
enum class ScaleKind {
    Pow10, // times 10^power
    Times, // times `factor` (mil, time units)
    Db,    // decibels to a ratio: 10^(x/20)
};

struct Scale {
    string_view name; // in lower case; empty for "no scale"
    ScaleKind kind;
    int power;
    double factor;
};

constexpr Scale kNoScale = {"", ScaleKind::Pow10, 0, 1.0};

// The first match wins, so a longer name comes before its start: `min`
// (minute) before `mi` (mil), and `me` (mega) before `m` (milli).
constexpr Scale kScales[] = {
    {"n", ScaleKind::Pow10, -9, 1.0},
    {"u", ScaleKind::Pow10, -6, 1.0},
    {"p", ScaleKind::Pow10, -12, 1.0},
    {"f", ScaleKind::Pow10, -15, 1.0},
    {"k", ScaleKind::Pow10, 3, 1.0},
    {"min", ScaleKind::Times, 0, 60.0},
    {"mi", ScaleKind::Times, 0, 25.4e-6},
    {"me", ScaleKind::Pow10, 6, 1.0},
    {"m", ScaleKind::Pow10, -3, 1.0},
    {"hr", ScaleKind::Times, 0, 3600.0},
    {"day", ScaleKind::Times, 0, 86400.0},
    {"yr", ScaleKind::Times, 0, 31536000.0},
    {"db", ScaleKind::Db, 0, 1.0},
    {"t", ScaleKind::Pow10, 12, 1.0},
    {"g", ScaleKind::Pow10, 9, 1.0},
    {"x", ScaleKind::Pow10, 6, 1.0},
    {"a", ScaleKind::Pow10, -18, 1.0},
    {"z", ScaleKind::Pow10, -21, 1.0},
    {"y", ScaleKind::Pow10, -24, 1.0},
};

const Scale& scale_at(string_view letters) {
    if (letters.empty()) return kNoScale; // most numbers of a netlist
    for (const Scale& scale : kScales) {
        if (starts_with_ignore_case(letters, scale.name)) return scale;
    }
    return kNoScale;
}

// Larger decimal exponents only give 0 or infinity
constexpr std::int64_t kExponentLimit = 100000;

// The powers of ten that a double holds exactly
constexpr double kExactPow10[] = {
    1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10, 1e11,
    1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22,
};
constexpr std::int64_t kMaxExactPow10 = 22;

// `mantissa` (digits with an optional `.`) times 10^exp10, when at most 15
// digits and an exact power of ten make it one correctly rounded operation,
// equal to a full conversion. Most numbers of a netlist are read here.
bool quick_decimal(string_view mantissa, std::int64_t exp10, double& value) {
    std::uint64_t digits = 0;
    int count = 0;
    std::int64_t fraction_digits = 0;
    bool in_fraction = false;
    for (char c : mantissa) {
        if (c == '.') {
            in_fraction = true;
            continue;
        }
        if (count == 15) return false;
        digits = digits * 10 + static_cast<std::uint64_t>(c - '0');
        ++count;
        if (in_fraction) ++fraction_digits;
    }
    std::int64_t exp = exp10 - fraction_digits;
    if (exp < -kMaxExactPow10 || exp > kMaxExactPow10) return false;
    double number = static_cast<double>(digits);
    value = exp < 0 ? number / kExactPow10[-exp] : number * kExactPow10[exp];
    return true;
}

// The nearest double to `mantissa` times 10^exp10; infinity when too large
double parse_decimal(string_view mantissa, std::int64_t exp10) {
    double value = 0;
    if (quick_decimal(mantissa, exp10, value)) return value;

    std::string text(mantissa);
    if (exp10 != 0) {
        text.push_back('e');
        text.append(std::to_string(exp10));
    }
#if defined(_LIBCPP_VERSION) && _LIBCPP_VERSION < 200000
    // The library of an older Clang has no `from_chars` for a double
    value = std::strtod(text.c_str(), nullptr);
#else
    const char* end = text.data() + text.size();
    std::from_chars_result result = std::from_chars(text.data(), end, value);
    if (result.ec == std::errc::result_out_of_range) {
        // Too large or too small: `strtod` gives infinity, zero or the
        // nearest tiny value
        value = std::strtod(text.c_str(), nullptr);
    }
#endif
    return value;
}

std::size_t digits_len(string_view s) {
    std::size_t n = 0;
    while (n < s.size() && is_ascii_digit(s[n])) ++n;
    return n;
}

std::size_t letters_len(string_view s) {
    std::size_t n = 0;
    while (n < s.size() && is_ascii_letter(s[n])) ++n;
    return n;
}

// The letters, digits and `_` at the start of `s`
std::size_t ignored_len(string_view s) {
    std::size_t n = 0;
    while (n < s.size() && (is_ascii_letter(s[n]) || is_ascii_digit(s[n]) || s[n] == '_')) ++n;
    return n;
}

} // namespace

bool scan_number(string_view s, ScannedNumber& out) {
    bool negative = starts_with(s, '-');
    std::size_t sign_len = starts_with_any(s, "+-") ? 1 : 0;

    // The mantissa: digits, with an optional `.`
    std::size_t at = sign_len;
    std::size_t int_digits = digits_len(s.substr(at));
    at += int_digits;
    std::size_t fraction_digits = 0;
    if (at < s.size() && s[at] == '.') {
        fraction_digits = digits_len(s.substr(at + 1));
        at += 1 + fraction_digits;
    }
    if (int_digits + fraction_digits == 0) return false;
    string_view mantissa = s.substr(sign_len, at - sign_len);

    // The exponent: `e`, an optional sign, digits. An `e` with no digits
    // after it is a letter
    std::int64_t exp10 = 0;
    bool has_exponent = false;
    if (at < s.size() && (s[at] == 'e' || s[at] == 'E')) {
        std::size_t digits_from = at + 1;
        bool negative_exponent = digits_from < s.size() && s[digits_from] == '-';
        if (starts_with_any(s.substr(digits_from), "+-")) ++digits_from;
        std::size_t exp_digits = digits_len(s.substr(digits_from));
        if (exp_digits > 0) {
            std::int64_t magnitude = 0;
            for (char c : s.substr(digits_from, exp_digits)) {
                magnitude = magnitude * 10 + (c - '0');
                if (magnitude > kExponentLimit) magnitude = kExponentLimit;
            }
            exp10 = negative_exponent ? -magnitude : magnitude;
            has_exponent = true;
            at = digits_from + exp_digits;
        }
    }

    // A scale factor or unit, then what is ignored; after an exponent the
    // scale factor is ignored too
    string_view letters = s.substr(at, letters_len(s.substr(at)));
    at += letters.size();
    const std::size_t ignored = ignored_len(s.substr(at));
    const Scale& named = scale_at(letters);
    const Scale& scale = has_exponent ? kNoScale : named;
    bool one_scale_name = !named.name.empty() && letters.size() == named.name.size();
    out.exact = ignored == 0 &&
                (letters.empty() || one_scale_name || equals_ignore_case(letters, "meg") ||
                 equals_ignore_case(letters, "mil"));

    double value = 0;
    switch (scale.kind) {
    case ScaleKind::Pow10:
        value = parse_decimal(mantissa, exp10 + scale.power);
        break;
    case ScaleKind::Times:
        value = parse_decimal(mantissa, exp10) * scale.factor;
        break;
    case ScaleKind::Db:
        value = std::pow(10.0, parse_decimal(mantissa, exp10) / 20.0);
        break;
    }
    out.value = negative ? -value : value;
    out.len = at + ignored;
    return true;
}

bool word_is_number(string_view word, double& value) {
    ScannedNumber number;
    if (!scan_number(word, number) || !std::isfinite(number.value)) return false;
    if (word.find_first_of("*/+-", number.len) != string_view::npos) return false;
    value = number.value;
    return true;
}

bool exact_number(string_view text, double& value) {
    ScannedNumber number;
    if (!scan_number(text, number) || !number.exact || number.len != text.size()) return false;
    value = number.value;
    return true;
}

} // namespace spice
