// The rows of an answer in which arrays and buses are folded (src/query/answers.h), as lines: one
// stands for many devices or blocks that are alike, `xff<{i}>` with `i=0..31`.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "agent/bench.h"
#include "agent/words.h"
#include "query/answers.h"
#include "query/patterns.h"

namespace spice::agent {

// Names with what stands behind each: a pin with its net, a net with what is on it. Of more than a
// few names, each bus is one of the texts: `a<{7..0}>=b<{0..7}>`
Texts with_buses(const std::vector<query::NamePair>& names);
// Lines; of more than a few, eight or more that differ only in their numbers are one:
// `The gate of m{i} is open. for i=0..7 (8 of them)`
Texts with_rows(const Texts& lines);

// `for i=0..31 (32 of them)`; empty for one
std::string range_text(const std::string& range, std::size_t count);
// Pins with their nets by what they do, `in a=n{i}; out y=n{i+1}; supply vdd=vdd vss=0`
std::string pins_text(const std::vector<query::PinGroup>& groups);
std::string row_text(const query::LevelLine& row);

// A text of the library (src/query) with the names of the tools, where it names queries
std::string in_tool_words(std::string text);
// The same as a sentence
std::string tool_text(const std::string& text);
// What is uncertain in an answer, a line for each: what it was read from, and what is wrong in the
// netlist
Texts notes_of(const std::vector<std::string>& caveats);

// The elements of a level, those that are alike in one row: `most` of the rows from the `first` one
// on
struct LevelRows {
    Texts rows;
    std::size_t total = 0; // the rows of the level
    std::vector<query::LevelKind> kinds;
    std::size_t wires = 0; // the lines of an extraction that are left out
    Texts notes;
};
bool level_rows(Bench& bench, const std::string& path, std::size_t first, std::size_t most,
                LevelRows& rows, std::string& fault);
// `4,000 nand2, 120 nch`
std::string kinds_text(const std::vector<query::LevelKind>& kinds, std::size_t most);

} // namespace spice::agent
