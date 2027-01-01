// The rows that differ only in their numbers as one row (query/patterns.h). Each list here is also
// written out again from its patterns: nothing may be lost, and nothing may be added.
#include "query/patterns.h"

#include <algorithm>
#include <map>
#include <random>
#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace {

using namespace spice::query;
using std::string;
using Values = std::map<char, long>;

// `8*i+j-1`, `31-i:02`
string value_of(const string& expression, const Values& values) {
    const size_t colon = expression.find(':');
    const size_t width = colon == string::npos ? 0 : std::stoul(expression.substr(colon + 1));
    long sum = 0, sign = 1, factor = 1;
    for (size_t k = 0; k < std::min(colon, expression.size());) {
        const char c = expression[k];
        if (c == '+' || c == '-') {
            sign = c == '-' ? -1 : 1, factor = 1;
            ++k;
        } else if (c == '*') {
            ++k;
        } else if (c >= '0' && c <= '9') {
            size_t used = 0;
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
    string text = std::to_string(sum);
    while (text.size() < width) text.insert(0, "0");
    return text;
}

string written_out(const string& text, const Values& values) {
    string out;
    for (size_t k = 0; k < text.size();) {
        if (text[k] != '{') {
            out.push_back(text[k++]);
            continue;
        }
        const size_t end = text.find('}', k);
        out += value_of(text.substr(k + 1, end - k - 1), values);
        k = end + 1;
    }
    return out;
}

// The parts of `text` between the separators
std::vector<string> split(const string& text, const string& separator) {
    std::vector<string> parts;
    for (size_t k = 0;;) {
        const size_t end = text.find(separator, k);
        parts.push_back(text.substr(k, end - k));
        if (end == string::npos) return parts;
        k = end + separator.size();
    }
}

// The numbers of `0..3,7,9..15..2`
std::vector<long> numbers_of(const string& list) {
    std::vector<long> numbers;
    for (const string& piece : split(list, ",")) {
        const std::vector<string> ends = split(piece, "..");
        const long first = std::stol(ends[0]);
        const long last = ends.size() > 1 ? std::stol(ends[1]) : first;
        const long by = ends.size() > 2 ? std::stol(ends[2]) : 1;
        for (long v = first; by > 0 ? v <= last : v >= last; v += by) numbers.push_back(v);
    }
    return numbers;
}

// Every setting of `i=0..9, j=0..39`
std::vector<Values> settings_of(const string& range) {
    std::vector<Values> all = {{}};
    if (range.empty()) return all;
    for (const string& variable : split(range, ", ")) {
        std::vector<Values> next;
        for (const Values& values : all) {
            for (const long v : numbers_of(variable.substr(2))) {
                next.push_back(values);
                next.back()[variable[0]] = v;
            }
        }
        all = std::move(next);
    }
    return all;
}

std::vector<std::vector<string>> written_out(const std::vector<Pattern>& patterns) {
    std::vector<std::vector<string>> rows;
    for (const Pattern& pattern : patterns) {
        const std::vector<Values> settings = settings_of(pattern.range);
        EXPECT_EQ(settings.size(), pattern.count);
        for (const Values& values : settings) {
            rows.emplace_back();
            for (const string& text : pattern.texts) {
                rows.back().push_back(written_out(text, values));
            }
        }
    }
    return rows;
}

std::vector<Pattern> checked(const std::vector<std::vector<string>>& texts) {
    std::vector<PatternRow> rows;
    for (const auto& row : texts) rows.push_back(PatternRow{row, 0});
    std::vector<Pattern> patterns = patterns_of(rows);
    std::vector<std::vector<string>> given = texts, out = written_out(patterns);
    std::sort(given.begin(), given.end());
    std::sort(out.begin(), out.end());
    EXPECT_EQ(given, out);
    return patterns;
}

string num(long n) { return std::to_string(n); }

TEST(Patterns, AnArrayOfInstancesIsOneRow) {
    std::vector<std::vector<string>> rows;
    for (long k = 0; k < 32; ++k) {
        rows.push_back({"x" + num(k) + ".a", "n" + num(k), "n" + num(k + 1)});
    }
    const std::vector<Pattern> patterns = checked(rows);
    ASSERT_EQ(patterns.size(), 1u);
    EXPECT_EQ(patterns[0].texts, (std::vector<string>{"x{i}.a", "n{i}", "n{i+1}"}));
    EXPECT_EQ(patterns[0].range, "i=0..31");
    EXPECT_EQ(patterns[0].count, 32u);
    EXPECT_EQ(patterns[0].first, 0u);
}

TEST(Patterns, ArraysOfArraysHaveMoreVariables) {
    std::vector<std::vector<string>> rows;
    for (long t = 0; t < 3; ++t) {
        for (long l = 0; l < 4; ++l) {
            for (long b = 0; b < 2; ++b) {
                rows.push_back({"xt" + num(t) + ".xl" + num(l) + ".q[" + num(b) + "]",
                                "w" + num(8 * t + 2 * l + b), "r" + num(3 - l)});
            }
        }
    }
    const std::vector<Pattern> patterns = checked(rows);
    ASSERT_EQ(patterns.size(), 1u);
    EXPECT_EQ(patterns[0].texts,
              (std::vector<string>{"xt{i}.xl{j}.q[{k}]", "w{8*i+2*j+k}", "r{3-j}"}));
    EXPECT_EQ(patterns[0].range, "i=0..2, j=0..3, k=0..1");
}

TEST(Patterns, TwoRowsAndOthersStayAsTheyAre) {
    const std::vector<std::vector<string>> rows = {{"x0", "a"}, {"x1", "a"}, {"y", "a"},
                                                   {"x5", "b"}, {"x5", "b"}, {"x5", "b"}};
    const std::vector<Pattern> patterns = checked(rows);
    EXPECT_EQ(patterns.size(), rows.size());
    for (const Pattern& pattern : patterns) EXPECT_EQ(pattern.range, "");
    EXPECT_EQ(patterns[0].texts, rows[0]);
    EXPECT_EQ(patterns[2].first, 2u);
}

TEST(Patterns, RowsOfDifferentKindsStayApart) {
    std::vector<PatternRow> rows;
    for (size_t k = 0; k < 8; ++k) rows.push_back(PatternRow{{"x" + std::to_string(k)}, k / 4});
    const std::vector<Pattern> patterns = patterns_of(rows);
    ASSERT_EQ(patterns.size(), 2u);
    EXPECT_EQ(patterns[0].range, "i=0..3");
    EXPECT_EQ(patterns[1].range, "i=4..7");
}

TEST(Patterns, AVariableCanGoOverAList) {
    std::vector<std::vector<string>> rows;
    for (long k : {0, 1, 2, 3, 5, 6, 9, 11, 13, 15, 40}) {
        rows.push_back({"x" + num(k), "n" + num(k + 1)});
    }
    const std::vector<Pattern> patterns = checked(rows);
    ASSERT_EQ(patterns.size(), 1u);
    EXPECT_EQ(patterns[0].texts, (std::vector<string>{"x{i}", "n{i+1}"}));
    EXPECT_EQ(patterns[0].range, "i=0..3,5,6,9..15..2,40");
    EXPECT_EQ(patterns[0].count, 11u);
    EXPECT_EQ(name_patterns({"m7", "m1", "m2", "m12"}), std::vector<string>{"m{1,2,7,12}"});
}

// The same pins in each of 72 blocks, with no order in their numbers
TEST(Patterns, AListIsTheSameInEachBlock) {
    std::vector<string> names;
    for (long c = 0; c < 9; ++c) {
        for (long b = 0; b < 8; ++b) {
            for (long u : {52, 67, 78, 113}) {
                names.push_back("xc" + num(c) + ".xb" + num(b) + ".u" + num(u) + ".rn");
            }
        }
    }
    EXPECT_EQ(name_patterns(names),
              std::vector<string>{"xc{0..8}.xb{0..7}.u{52,67,78,113}.rn"});
}

TEST(Patterns, ALongListIsCut) {
    std::vector<std::vector<string>> rows;
    for (long t = 0; t < 2; ++t) {
        for (long k = 0; k < 500; ++k) rows.push_back({"x" + num(t) + ".m" + num(k * k)});
    }
    const std::vector<Pattern> patterns = checked(rows);
    EXPECT_GT(patterns.size(), 3u);
    for (const Pattern& pattern : patterns) EXPECT_LT(pattern.range.size(), 800u);
}

// What two blocks of two rows have in common is by chance: no row says it.
TEST(Patterns, AFewRowsWithMixedNumbersStayAsTheyAre) {
    const std::vector<std::vector<string>> rows = {{"b1_6"}, {"b1_7"}, {"b2_0"}, {"b2_1"}};
    EXPECT_EQ(checked(rows).size(), 4u);
    EXPECT_EQ(name_patterns({"b1_0", "b1_1", "b2_0", "b2_1"}),
              std::vector<string>{"b{1..2}_{0..1}"});
}

// `{32*i+j}` and `{i+4}`, and not `{32*i+j-128}` and `{i}`
TEST(Patterns, AVariableStartsWhereTheNumbersAreShort) {
    std::vector<std::vector<string>> rows;
    for (long t = 4; t < 8; ++t) {
        for (long k = 0; k < 32; ++k) {
            rows.push_back({"x" + num(32 * (t - 4) + k), "n" + num(t) + "_" + num(k)});
        }
    }
    const std::vector<Pattern> patterns = checked(rows);
    ASSERT_EQ(patterns.size(), 1u);
    EXPECT_EQ(patterns[0].texts, (std::vector<string>{"x{32*i+j}", "n{i+4}_{j}"}));
    EXPECT_EQ(patterns[0].range, "i=0..3, j=0..31");
}

TEST(Patterns, NumbersWithAZeroInFrontKeepTheirWidth) {
    std::vector<std::vector<string>> rows;
    for (const char* name : {"b08", "b09", "b10", "b11"}) {
        rows.push_back({name, string(name) + "x"});
    }
    const std::vector<Pattern> patterns = checked(rows);
    ASSERT_EQ(patterns.size(), 1u);
    EXPECT_EQ(patterns[0].texts[0], "b{i:02}");
    EXPECT_EQ(name_patterns({"b08", "b09", "b10", "b11"}), std::vector<string>{"b{08..11}"});
    // A width of its own is another name.
    EXPECT_EQ(name_patterns({"b08", "b9", "b10", "b11"}),
              (std::vector<string>{"b9", "b{08,10,11}"}));
}

TEST(Patterns, LongNumbersAreText) {
    const std::vector<string> names = {"n123456789012345678901", "n123456789012345678902",
                                       "n123456789012345678903"};
    EXPECT_EQ(name_patterns(names), names);
}

TEST(Patterns, NamesHaveTheirRangesInThem) {
    std::vector<string> names;
    for (long t = 0; t < 10; ++t) {
        for (long l = 0; l < 40; ++l) names.push_back("x" + num(t) + ".l" + num(l) + ".q");
    }
    std::shuffle(names.begin(), names.end(), std::mt19937(1));
    EXPECT_EQ(name_patterns(names), std::vector<string>{"x{0..9}.l{0..39}.q"});
    EXPECT_EQ(name_patterns({"a0", "a2", "a4", "a6"}), std::vector<string>{"a{0..6..2}"});
    // Two numbers that go together are no product.
    EXPECT_EQ(name_patterns({"x0.y0", "x1.y1", "x2.y2"}),
              std::vector<string>{"x{i}.y{i} for i=0..2"});
}

TEST(Patterns, PinsInARowGoOneByOne) {
    std::vector<NamePair> pairs;
    for (long k = 31; k >= 0; --k) pairs.emplace_back("d<" + num(k) + ">", "n" + num(31 - k));
    pairs.emplace_back("ck", "ck");
    for (long k = 0; k < 4; ++k) pairs.emplace_back("t" + num(k), "vss");
    pairs.emplace_back("a0", "n0");
    pairs.emplace_back("a1", "n1");
    EXPECT_EQ(pair_patterns(pairs), (std::vector<NamePair>{{"d<{31..0}>", "n{0..31}"},
                                                           {"ck", "ck"},
                                                           {"t{0..3}", "vss"},
                                                           {"a0", "n0"},
                                                           {"a1", "n1"}}));
}

TEST(Patterns, PinsOfTwoBusesCanTakeTurns) {
    std::vector<NamePair> pairs;
    for (long k = 0; k < 4; ++k) {
        pairs.emplace_back("bl" + num(k), "b3_" + num(k));
        pairs.emplace_back("blb" + num(k), "bb3_" + num(3 - k));
        if (k == 1) pairs.emplace_back("en", "en3");
    }
    EXPECT_EQ(pair_patterns(pairs), (std::vector<NamePair>{{"bl{0..3}", "b3_{0..3}"},
                                                           {"blb{0..3}", "bb3_{3..0}"},
                                                           {"en", "en3"}}));
}

TEST(Patterns, ARangeInARowCanMoveWithIt) {
    std::vector<std::vector<string>> rows;
    for (long k = 0; k < 4; ++k) {
        rows.push_back({"x" + num(k), "d[{" + num(8 * k) + ".." + num(8 * k + 7) + "}]"});
    }
    std::vector<PatternRow> given;
    for (const auto& row : rows) given.push_back(PatternRow{row, 0});
    const std::vector<Pattern> patterns = patterns_of(given);
    ASSERT_EQ(patterns.size(), 1u);
    EXPECT_EQ(patterns[0].texts[1], "d[{8*i..8*i+7}]");
}

// Random lists: pieces of arrays with holes, in any order
TEST(Patterns, WrittenOutTheyAreTheSameRows) {
    std::mt19937 random(7);
    const auto below = [&random](long n) {
        return static_cast<long>(random() % static_cast<unsigned long>(n));
    };
    for (int round = 0; round < 300; ++round) {
        std::vector<std::vector<string>> rows;
        const long arrays = 1 + below(3);
        for (long a = 0; a < arrays; ++a) {
            const long outer = 1 + below(5), inner = 1 + below(9);
            const long by = below(20) - 5, hole = below(30);
            const bool is_padded = below(4) == 0;
            for (long i = 0; i < outer; ++i) {
                for (long j = 0; j < inner; ++j) {
                    if (below(40) == hole) continue;
                    string second = num(100 + by * i - j);
                    if (is_padded) second.insert(0, "0");
                    rows.push_back({"x" + num(i) + "_" + num(j), "n" + second,
                                    a == 1 ? "k" : "m" + num(3 * i + below(20) / 19)});
                }
            }
        }
        std::shuffle(rows.begin(), rows.end(), random);
        checked(rows);
    }
}

} // namespace
