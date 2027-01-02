// What is different between two versions of a netlist, as lines: cell by cell, and in each one the
// elements, `changed MPD2 (line 67): g pd_n → pdb`.
#pragma once

#include <cstddef>
#include <string>

#include "agent/bench.h"
#include "agent/words.h"

namespace spice::agent {

// Which part of it
struct Part {
    std::string cell;      // only this one; empty: all
    std::size_t first = 1; // of its differences
};

// `changes`: an answer of view::changes. `with`: what the netlist that is open is compared with
bool difference_text(const Bench& bench, const Value& changes, const std::string& with,
                     const Part& part, std::string& text);

} // namespace spice::agent
