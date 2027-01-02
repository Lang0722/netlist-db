// Rows that differ only in the numbers of their names, as one row: a bus, an array of instances,
// the registers behind a clock. Nothing is lost: the row says for which numbers it stands.
//
//     x0.a  n0        x{i}.a  n{i+1}   for i=0..31
//     x1.a  n1   =>
//     ...
//
// A number in braces is an expression of `i`, `j`, ...; `{i:02}` has two digits at least. A
// variable goes over a range, or over a list: `i=0..3,7,9`, and `i=0..30..2` for the even numbers.
// A name alone has them in it: `x{0..31}.q`, `m{0..3,7,9}`.
#pragma once

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace spice::query {

struct PatternRow {
    std::vector<std::string> texts;
    // Rows of different kinds do not become one. Not shown.
    std::size_t kind = 0;
};

struct Pattern {
    std::vector<std::string> texts; // those of a row, with expressions for the numbers
    std::string range;              // `i=0..9, j=0..3,7`; empty for one row
    std::size_t count = 1;          // of its rows
    std::size_t first = 0;          // the first of them in the list that was given
};

// In the order of the first row that is like each one; the patterns of rows that are alike are in
// the order of their numbers. One stands for `fewest` rows or more, or for one.
std::vector<Pattern> patterns_of(const std::vector<PatternRow>& rows, std::size_t fewest = 3);

// Of names alone: `x{0..7}.q`, or `x{i}.y{i} for i=0..7`
std::vector<std::string> name_patterns(const std::vector<std::string>& names);

// Of pairs, as the pins of an instance with their nets: three or more that are alike become one, in
// the place of the first. Its numbers go together one by one: `d[{31..0}]` and `n{0..31}`.
using NamePair = std::pair<std::string, std::string>;
std::vector<NamePair> pair_patterns(const std::vector<NamePair>& pairs);

} // namespace spice::query
