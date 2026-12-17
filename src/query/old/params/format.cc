#include "query/old/params/format.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "query/old/text.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace spice::query::old {

namespace {

using std::string;
using std::string_view;

// `text` without the zeros at the end of its decimals, and without a
// point that ends it
string without_end_zeros(string text) {
    if (text.find('.') == string::npos) return text;
    text.erase(text.find_last_not_of('0') + 1);
    if (text.back() == '.') text.pop_back();
    return text;
}

std::size_t digits_end(string_view word, std::size_t at) {
    while (at < word.size() && is_ascii_digit(word[at])) ++at;
    return at;
}

// Whether all of `word` is a decimal number: a sign, digits with a point
// among them, an exponent
bool is_decimal_number(string_view word) {
    std::size_t at = !word.empty() && (word[0] == '-' || word[0] == '+') ? 1 : 0;
    std::size_t whole_end = digits_end(word, at);
    std::size_t digits = whole_end - at;
    at = whole_end;
    if (at < word.size() && word[at] == '.') {
        std::size_t decimals_end = digits_end(word, at + 1);
        digits += decimals_end - (at + 1);
        at = decimals_end;
    }
    if (digits == 0) return false;
    if (at < word.size() && (word[at] == 'e' || word[at] == 'E')) {
        ++at;
        if (at < word.size() && (word[at] == '-' || word[at] == '+')) ++at;
        std::size_t exponent_end = digits_end(word, at);
        if (exponent_end == at) return false;
        at = exponent_end;
    }
    return at == word.size();
}

} // namespace

string short_number(double x) {
    if (x == 0) return "0";
    if (!std::isfinite(x)) return plain_text(x);
    // 7 significant digits: `d.dddddde-12`
    string rounded = exp_text(x, 6);
    std::size_t e = rounded.find('e');
    int exponent = std::atoi(rounded.c_str() + e + 1);
    if (exponent < -3 || exponent > 6) {
        return without_end_zeros(rounded.substr(0, e)) + rounded.substr(e);
    }
    char plain[32];
    std::snprintf(plain, sizeof plain, "%.*f", 6 - exponent, std::strtod(rounded.c_str(), nullptr));
    return without_end_zeros(plain);
}

string short_numbers(string_view message) {
    string text;
    for (bool more = true; more;) {
        std::size_t space = message.find(' ');
        more = space != string_view::npos;
        string_view word = message.substr(0, space);
        if (word.size() > 12 && is_decimal_number(word)) {
            text += short_number(std::strtod(string(word).c_str(), nullptr));
        } else {
            text += word;
        }
        if (more) {
            text += ' ';
            message.remove_prefix(space + 1);
        }
    }
    return text;
}

string cut_for_reason(string_view text) {
    std::size_t end = characters_end(text, 120);
    return end == text.size() ? string(text) : string(text.substr(0, end)) + "…";
}

} // namespace spice::query::old
