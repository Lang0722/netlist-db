#include "agent/words.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "text/chars.h"

namespace spice::agent {

using std::size_t;
using std::string;
using std::string_view;

string plain(double x, int digits) {
    char text[40];
    std::snprintf(text, sizeof text, "%.*g", digits, x);
    const double rounded = std::strtod(text, nullptr);
    if (std::fabs(rounded) >= 1 && std::fabs(rounded) < 1e15 && std::strchr(text, 'e') != nullptr) {
        std::snprintf(text, sizeof text, "%.0f", rounded); // (`1.02e+03`)
    }
    return text;
}

string si(double x, int digits) {
    struct Sign {
        double size;
        const char* text;
    };
    static constexpr Sign kSigns[] = {{1e12, "t"},  {1e9, "g"},   {1e6, "meg"}, {1e3, "k"},
                                      {1, ""},      {1e-3, "m"},  {1e-6, "u"},  {1e-9, "n"},
                                      {1e-12, "p"}, {1e-15, "f"}, {1e-18, "a"}};
    if (x == 0) return "0";
    if (!std::isfinite(x)) return std::isnan(x) ? "?" : x > 0 ? "infinity" : "-infinity";
    for (const Sign& sign : kSigns) {
        // (0.9999999 is written as 1)
        if (std::fabs(x) >= sign.size * 0.9999995) {
            return plain(x / sign.size, digits) + sign.text;
        }
    }
    char text[40];
    std::snprintf(text, sizeof text, "%.3e", x);
    return text;
}

string whole(std::uint64_t n) {
    string text = std::to_string(n);
    for (size_t at = text.size(); at > 3; at -= 3) text.insert(at - 3, 1, ',');
    return text;
}

string count(std::uint64_t n, string_view one, string_view many) {
    const string word = n == 1 ? string(one) : many.empty() ? string(one) + "s" : string(many);
    return whole(n) + " " + word;
}

string bytes(std::uint64_t n) {
    const auto x = static_cast<double>(n);
    if (n < 1000) return std::to_string(n) + " B";
    return n < 1'000'000       ? plain(x / 1e3, 3) + " kB"
           : n < 1'000'000'000 ? plain(x / 1e6, 3) + " MB"
                               : plain(x / 1e9, 3) + " GB";
}

string joined(const Texts& texts, string_view between) {
    string all;
    bool is_first = true;
    for (const string& text : texts) {
        if (!is_first) all += between;
        is_first = false;
        all += text;
    }
    return all;
}

string in_brackets(std::initializer_list<string_view> texts) {
    Texts there;
    for (const string_view text : texts) {
        if (!text.empty()) there.emplace_back(text);
    }
    return there.empty() ? "" : " (" + joined(there) + ")";
}

string first_of(const Texts& texts, size_t most, string_view between) {
    if (texts.size() <= most) return joined(texts, between);
    return joined({texts.begin(), texts.begin() + static_cast<std::ptrdiff_t>(most)}, between) +
           " …";
}

string few_of(const Texts& texts, size_t most, string_view between) {
    if (texts.size() <= most) return joined(texts, between);
    return joined({texts.begin(), texts.begin() + static_cast<std::ptrdiff_t>(most)}, between) +
           string(between) + "and " + whole(texts.size() - most) + " more";
}

string sentence(string text) {
    if (!text.empty() && is_ascii_letter(text[0])) {
        text[0] = static_cast<char>(text[0] >= 'a' ? text[0] - 'a' + 'A' : text[0]);
    }
    return text;
}

bool starts_in(size_t first, size_t all, string& fault) {
    if (first <= std::max<size_t>(1, all)) return true;
    fault = "The list has only " + count(all, "entry", "entries") + ".";
    return false;
}

string part_text(size_t first, size_t shown, size_t all) {
    if (shown == all) return "";
    return ", " + whole(first) + " to " + whole(first + shown - 1) + " of " + whole(all);
}

size_t fitting(const Texts& lines, size_t others) {
    size_t size = others, count = 0;
    for (; count < lines.size(); ++count) {
        size += lines[count].size() + 1;
        if (size > kMostLetters) break;
    }
    return std::min(lines.size(), std::max<size_t>(1, count));
}

Lines& Lines::add(string line) {
    if (!line.empty()) lines_.push_back(std::move(line));
    return *this;
}

Lines& Lines::add(const Texts& lines) {
    for (const string& line : lines) add(line);
    return *this;
}

string cut(string text) {
    if (text.size() <= kMostLetters) return text;
    // (a block with a thousand pins has one line, and it alone can be longer)
    const size_t line = text.rfind('\n', kMostLetters);
    size_t end = line != string::npos && line > kMostLetters / 2 ? line : kMostLetters;
    while (end > 0 && continues_character(text[end])) --end;
    return text.substr(0, end) + "\n… cut here: ask for a smaller part.";
}

} // namespace spice::agent
