// The lines that say what to print and what to measure: `.print`, `.probe`, `.plot`, `.graph`
// and `.meas`. Rules measured on HSPICE: golden/NOTES.md, "Outputs and measures".
#pragma once

#include <string_view>
#include <vector>

#include "failure.h"
#include "scan/cursor.h"
#include "spice/tree.h"

namespace spice {

// Whether `command` (`print`) is one of the four output lines
bool is_output(std::string_view command);

// Whether `word`, with no parentheses after it, is an output: `power`, or one of an `.ac` or a
// `.noise` (`out_ac_words`, `out_analysis_words`). `v1#branch` is not one.
bool is_output_word(std::string_view word);

// The text after the name of the output line `command`, up to the end of the statement: `c`
// moves to the next one. HSPICE ignores most of what it does not read, with a warning: that is
// in `ignored`, and not in `output`.
bool read_output(Cursor& c, std::string_view command, Output& output,
                 std::vector<Diagnostic>& ignored, Failure& failure);

// The same for a `.meas` line, where HSPICE ignores nothing
bool read_measure(Cursor& c, Measure& measure, Failure& failure);

} // namespace spice
