#include "text/number_text.h"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace spice {

namespace {

// `inf`, `-inf`, `NaN`, or "" for a finite value
std::string not_finite_text(double x) {
    if (std::isnan(x)) return "NaN";
    if (std::isinf(x)) return x < 0 ? "-inf" : "inf";
    return "";
}

// `1.2e-04` gives `1.2e-4`, `1.2e+00` gives `1.2e0`
std::string with_short_exponent(const std::string& text) {
    std::size_t e = text.find('e');
    if (e == std::string::npos) return text;
    std::string out = text.substr(0, e + 1);
    std::size_t at = e + 1;
    if (text[at] == '-') out.push_back('-');
    if (text[at] == '-' || text[at] == '+') ++at;
    while (at + 1 < text.size() && text[at] == '0') ++at;
    out.append(text, at, std::string::npos);
    return out;
}

std::string without_end_zeros(std::string text) {
    if (text.find('.') == std::string::npos) return text;
    text.erase(text.find_last_not_of('0') + 1);
    if (text.back() == '.') text.pop_back();
    return text;
}

} // namespace

std::string exp_text(double x) {
    std::string special = not_finite_text(x);
    if (!special.empty()) return special;
    char buffer[40];
    auto end = std::to_chars(buffer, buffer + sizeof buffer, x, std::chars_format::scientific);
    return with_short_exponent(std::string(buffer, end.ptr));
}

std::string exp_text(double x, int digits) {
    std::string special = not_finite_text(x);
    if (!special.empty()) return special;
    char buffer[80];
    int len = std::snprintf(buffer, sizeof buffer, "%.*e", digits, x);
    return with_short_exponent(std::string(buffer, static_cast<std::size_t>(len)));
}

std::string plain_text(double x) {
    std::string special = not_finite_text(x);
    if (!special.empty()) return special;
    // The common case: a count such as NF
    if (std::fabs(x) < 1e15 && x == std::trunc(x) && x != 0) {
        char buffer[24];
        auto end = std::to_chars(buffer, buffer + sizeof buffer, static_cast<long long>(x));
        return std::string(buffer, end.ptr);
    }
    // The shortest digits laid out without an exponent: `1.2e20` gives
    // `120000000000000000000` (fixed `std::to_chars` gives the exact digits
    // of a large number instead).
    std::string text = exp_text(x); // `-d.ddde-7`
    std::string out;
    if (text[0] == '-') {
        out.push_back('-');
        text.erase(0, 1);
    }
    std::size_t e = text.find('e');
    int exponent = std::atoi(text.c_str() + e + 1);
    std::string digits;
    for (char c : text.substr(0, e)) {
        if (c != '.') digits.push_back(c);
    }
    int last = static_cast<int>(digits.size()) - 1; // the place of the last digit
    if (exponent >= last) {
        out += digits;
        out.append(static_cast<std::size_t>(exponent - last), '0');
    } else if (exponent >= 0) {
        std::size_t whole = static_cast<std::size_t>(exponent) + 1;
        out += digits.substr(0, whole) + "." + digits.substr(whole);
    } else {
        out += "0.";
        out.append(static_cast<std::size_t>(-exponent - 1), '0');
        out += digits;
    }
    return out;
}

std::string exact_text(double x) {
    std::string special = not_finite_text(x);
    if (!special.empty()) return special;
    char buffer[40];
    auto end = std::to_chars(buffer, buffer + sizeof buffer, x);
    return with_short_exponent(std::string(buffer, end.ptr));
}

std::string short_text(double x) {
    std::string exact = exp_text(x);
    if (exact.size() <= 12) return exact;
    auto near_in = [x](int digits) {
        double back = std::strtod(exp_text(x, digits).c_str(), nullptr);
        return std::fabs(back - x) <= std::fabs(x) * 1e-12;
    };
    if (!near_in(15)) return exact;
    // One more digit can only come nearer to `x`, so a binary search works
    int low = 0, high = 15;
    while (low < high) {
        int middle = (low + high) / 2;
        if (near_in(middle)) {
            high = middle;
        } else {
            low = middle + 1;
        }
    }
    return exp_text(x, high);
}

std::string short_number(double x) {
    if (x == 0) return "0";
    if (!std::isfinite(x)) return plain_text(x);
    // 7 significant digits: `d.dddddde-12`
    const std::string rounded = exp_text(x, 6);
    const std::size_t e = rounded.find('e');
    const int exponent = std::atoi(rounded.c_str() + e + 1);
    if (exponent < -3 || exponent > 6) {
        return without_end_zeros(rounded.substr(0, e)) + rounded.substr(e);
    }
    char plain[32];
    std::snprintf(plain, sizeof plain, "%.*f", 6 - exponent, std::strtod(rounded.c_str(), nullptr));
    return without_end_zeros(plain);
}

} // namespace spice
