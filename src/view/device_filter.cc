#include "view/device_filter.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

#include "scan/number.h"
#include "text/chars.h"
#include "view/pattern.h"

namespace spice::view {

using std::size_t;
using std::string;
using std::string_view;
using About = Condition::About;
using Is = Condition::Is;

namespace {

About about_of(string_view name) {
    static constexpr std::array<std::pair<string_view, About>, 8> kTexts = {
        {{"name", About::Name},
         {"model", About::Model},
         {"cell", About::Cell},
         {"in", About::Cell},
         {"type", About::Type},
         {"region", About::Region},
         {"path", About::Path},
         {"net", About::Net}}};
    for (const auto& [text, about] : kTexts) {
        if (name == text) return about;
    }
    if (is_one_of(name, {"w/l", "wl", "width", "value", "w", "l", "m", "nf"})) return About::Size;
    return is_one_of(name, {"id", "current", "vgs", "vds", "vth", "vdsat", "vov", "margin", "gm",
                            "gds", "gm/id", "gmid"})
               ? About::AtPoint
               : About::Other;
}

bool is_sign(char c) { return c == '<' || c == '>' || c == '=' || c == '!'; }

// The end of `<3>` or `<7:0>`, which belongs to the name of a bus, or `at` when there is no such
size_t after_index(string_view word, size_t at) {
    size_t end = at + 1;
    while (end < word.size() && (is_ascii_digit(word[end]) || word[end] == ':')) ++end;
    return end > at + 1 && end < word.size() && word[end] == '>' ? end + 1 : at;
}

// Where the sign of a condition is; npos: it has none
size_t sign_in(string_view word) {
    for (size_t k = 0; k < word.size(); ++k) {
        if (!is_sign(word[k])) continue;
        if (word[k] == '!' && word.substr(k, 2) != "!=") continue; // (`vdd!`)
        if (word[k] == '<') {
            if (const size_t end = after_index(word, k); end != k) {
                k = end - 1;
                continue;
            }
        }
        return k;
    }
    return string_view::npos;
}

// The words: what is between spaces or commas, where a sign takes the spaces around it, and
// without an `and` between two of them
std::vector<string> words_of(string_view text) {
    string all;
    for (size_t k = 0; k < text.size(); ++k) {
        const char c = text[k] == ',' || text[k] == '\t' || text[k] == '\n' ? ' ' : text[k];
        // (`l < 40n`, but not the space before a name with `vdd!` at its end)
        const bool is_start = is_sign(c) && (c != '!' || text.substr(k, 2) == "!=");
        if (c == ' ' && !all.empty() && is_sign(all.back()) && all.back() != '!' &&
            sign_in(all.substr(all.rfind(' ') + 1)) != string_view::npos &&
            !(all.back() == '>' && after_index(all, all.rfind('<')) == all.size())) {
            continue;
        }
        if (is_start) {
            while (!all.empty() && all.back() == ' ') all.pop_back();
        }
        all += c;
    }
    std::vector<string> words;
    for (size_t at = 0; at < all.size();) {
        const size_t end = std::min(all.find(' ', at), all.size());
        const string word = all.substr(at, end - at);
        if (!word.empty() && word != "&&" && !equals_ignore_case(word, "and")) {
            words.push_back(word);
        }
        at = end + 1;
    }
    return words;
}

bool read_condition(const string& word, Condition& one, string& fault) {
    const size_t at = sign_in(word);
    if (at == string_view::npos) {
        one.value = word;
        if (is_one_of(word, {"or", "||", "|", "not"})) {
            fault = equals_ignore_case(word, "not")
                        ? "the filter has no `not`: != is for what must not be"
                        : "the filter has no `or`, all of it must hold: ask once for each";
            return false;
        }
        return true;
    }
    const size_t length = word.size() > at + 1 && word[at + 1] == '=' ? 2 : 1;
    const char sign = word[at];
    const string name = word.substr(0, at);
    one.name = ascii_lower(name);
    one.value = word.substr(at + length);
    one.is = sign == '='   ? Is::Equal
             : sign == '!' ? Is::Different
             : sign == '<' ? (length == 2 ? Is::AtMost : Is::Less)
                           : (length == 2 ? Is::AtLeast : Is::More);
    one.about = about_of(one.name);
    if (name.empty()) {
        fault = word + " says nothing of what it is about";
        return false;
    }
    if (one.value.empty()) {
        fault = word + " has no value";
        return false;
    }
    ScannedNumber number;
    if (scan_number(one.value, number) && number.len == one.value.size()) {
        one.number = number.value;
    }
    const bool is_text = one.about >= About::Name && one.about <= About::Net;
    if (is_text && one.is_of_numbers()) {
        fault = name + " is a text: only = and != can be used with it";
        return false;
    }
    const bool wants_number = one.about == About::Size || one.about == About::AtPoint;
    if ((wants_number || one.is_of_numbers()) && !one.has_number()) {
        fault = one.value + " is not a number";
        return false;
    }
    return true;
}

} // namespace

bool Condition::holds(double x) const {
    const double near = std::abs(number) * 1e-6;
    switch (is) {
    case Is::Equal: return std::abs(x - number) <= near;
    case Is::Different: return std::abs(x - number) > near;
    case Is::Less: return x < number - near;
    case Is::More: return x > number + near;
    case Is::AtMost: return x <= number + near;
    case Is::AtLeast: return x >= number - near;
    }
    return false;
}

bool Condition::is_same(string_view text) const {
    return is_pattern(value) ? fits_pattern(text, value) : equals_ignore_case(text, value);
}

bool Condition::is_part_of(string_view text) const {
    if (is_pattern(value)) return fits_pattern(text, value);
    for (size_t k = 0; k + value.size() <= text.size(); ++k) {
        if (equals_ignore_case(text.substr(k, value.size()), value)) return true;
    }
    return false;
}

bool read_filter(string_view text, std::vector<Condition>& all, string& fault) {
    for (const string& word : words_of(text)) {
        if (!read_condition(word, all.emplace_back(), fault)) return false;
    }
    return true;
}

} // namespace spice::view
