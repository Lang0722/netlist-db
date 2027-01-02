// Transistors that have to match, found by the way they are connected: those of a current mirror,
// and the two of a differential pair.
#pragma once

#include <string>
#include <vector>

#include "view/navigator.h"

namespace spice::view {

// Transistors in parallel, which act as one
struct Branch {
    std::vector<const ElementLine*> lines;
    std::string_view kind; // `nmos` or `pmos`
    std::string model;     // or the cell of the PDK; without the number of a bin
    NodeId drain = 0, gate = 0, source = 0;
    // Of each of them, 0 when they are not alike or not known
    double length = 0, width = 0, fingers = 1;
    double widths = 0;     // of all of them, with their `m`; 0: not known
    bool has_fins = false; // the width is a number of fins
    std::string text; // the sizes as they are written: when the numbers are not known, equal words
                      // are equal sizes
};

struct Match {
    bool is_mirror = false;
    std::vector<Branch> branches; // of a mirror, its reference first
    std::vector<Branch> tails;    // of a pair: the transistors that give it its current
};

// How many times as wide `one` is as `than`; 0: not known
double ratio_of(const Branch& one, const Branch& than);
bool is_as_long(const Branch& one, const Branch& other); // also when it is not known
std::string size_text(const Branch& one);                // `20 µm / 300 nm × 2`

} // namespace spice::view
