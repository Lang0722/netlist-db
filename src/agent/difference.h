// What is different between two versions of a netlist, as lines: cell by cell, and in each one the
// elements, `changed MPD2 (line 67): g pd_n → pdb`.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "agent/bench.h"
#include "agent/words.h"

namespace spice::agent {

// What the netlist that is open is compared with
struct Earlier {
    const Netlist& netlist;
    std::string name;           // what it is called in the answer: `the older ldo_v1.sp`
    std::vector<StandIn> texts; // those that it was read with in place of files
};

// Which part of it
struct Part {
    std::string cell;      // only this one; empty: all, and what that did to the checks
    std::size_t first = 1; // of its differences
};

bool difference_text(Bench& bench, const Earlier& was, const Part& part, std::string& text);

// What a change did to the checks: those that are new, and those that are gone. `was` and `now` are
// answers of Navigator::checks with all rows. A kind of which there are too many even for that is
// not compared, and the text says so
std::string news_of_checks(const Value& was, const Value& now, const Bench& bench);

} // namespace spice::agent
