// Writes the folded rows of the answers out again (query/patterns.h): the settings of
// `i=0..31, j=0,7`, and the names that `x{2*i+1}.y` and `d[{0..7}]` stand for.
#pragma once

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace unfold {

using Texts = std::vector<std::string>;
using Values = std::map<char, long>; // of the variables

inline std::string padded(long number, std::size_t width) {
    std::string text = std::to_string(number);
    while (text.size() < width) text.insert(0, "0");
    return text;
}

// `8*i+j-1`, `31-i:02`, `7`
inline std::string value_of(const std::string& expression, const Values& values) {
    const std::size_t colon = expression.find(':');
    const std::size_t width =
        colon == std::string::npos ? 0 : std::stoul(expression.substr(colon + 1));
    long sum = 0, sign = 1, factor = 1;
    for (std::size_t k = 0; k < std::min(colon, expression.size());) {
        const char c = expression[k];
        if (c == '+' || c == '-') {
            sign = c == '-' ? -1 : 1, factor = 1;
            ++k;
        } else if (c == '*') {
            ++k;
        } else if (c >= '0' && c <= '9') {
            std::size_t used = 0;
            const long number = std::stol(expression.substr(k), &used);
            k += used;
            if (k < expression.size() && expression[k] == '*') {
                factor = number;
            } else {
                sum += sign * number;
            }
        } else {
            sum += sign * factor * values.at(c);
            ++k;
        }
    }
    return padded(sum, width);
}

// The parts of `text` between the separators
inline Texts split(const std::string& text, const std::string& separator) {
    Texts parts;
    for (std::size_t k = 0;;) {
        const std::size_t end = text.find(separator, k);
        parts.push_back(text.substr(k, end - k));
        if (end == std::string::npos) return parts;
        k = end + separator.size();
    }
}

// The numbers of `0..3,7,9..15..2`, `08..11` and `4*i..4*i+3`, as they are written in a name
inline Texts numbers_of(const std::string& list, const Values& values = {}) {
    Texts numbers;
    for (const std::string& piece : split(list, ",")) {
        const Texts ends = split(piece, "..");
        const std::string from = value_of(ends[0], values);
        const bool is_padded = ends[0].size() > 1 && ends[0][0] == '0';
        const std::size_t width = is_padded                                ? ends[0].size()
                                  : ends[0].find(':') != std::string::npos ? from.size()
                                                                           : 0;
        const long first = std::stol(from);
        const long last = ends.size() > 1 ? std::stol(value_of(ends[1], values)) : first;
        const long by = ends.size() > 2 ? std::abs(std::stol(ends[2])) : 1;
        if (last >= first) {
            for (long v = first; v <= last; v += by) numbers.push_back(padded(v, width));
        } else {
            for (long v = first; v >= last; v -= by) numbers.push_back(padded(v, width));
        }
    }
    return numbers;
}

// Every setting of `i=0..9, j=0..39`
inline std::vector<Values> settings_of(const std::string& range) {
    std::vector<Values> all = {{}};
    if (range.empty()) return all;
    for (const std::string& variable : split(range, ", ")) {
        std::vector<Values> next;
        for (const Values& values : all) {
            for (const std::string& number : numbers_of(variable.substr(2))) {
                next.push_back(values);
                next.back()[variable[0]] = std::stol(number);
            }
        }
        all = std::move(next);
    }
    return all;
}

// The names of a pin, or of its net: the lists in it go together one by one, `d[{0..7}]`
inline Texts names_of(const std::string& text, const Values& values) {
    Texts names = {""};
    for (std::size_t k = 0; k < text.size();) {
        const std::size_t brace = std::min(text.find('{', k), text.size());
        for (std::string& name : names) name += text.substr(k, brace - k);
        if (brace == text.size()) break;
        const std::size_t end = text.find('}', brace);
        const Texts numbers = numbers_of(text.substr(brace + 1, end - brace - 1), values);
        if (names.size() == 1) names.resize(numbers.size(), names.front());
        for (std::size_t n = 0; n < names.size(); ++n) {
            names[n] += numbers[numbers.size() == 1 ? 0 : n];
        }
        k = end + 1;
    }
    return names;
}

// The name in one setting: it has no list in it
inline std::string name_of(const std::string& text, const Values& values) {
    const Texts names = names_of(text, values);
    EXPECT_EQ(names.size(), 1u) << text;
    return names.front();
}

} // namespace unfold
