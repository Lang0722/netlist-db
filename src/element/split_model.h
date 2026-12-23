// The words before the parameters of an M, Q or D line: which are the
// nodes, which is the model name, and which are the numbers after it.
#pragma once

#include <string_view>
#include <vector>

#include "failure.h"
#include "scan/cursor.h"
#include "spice/tree.h"

namespace spice {

struct ModelSplit {
    std::vector<Span> nodes;
    Span model;
    std::vector<Value> positional; // the numbers after the model name
};

// Splits `words`, the words before the parameters of an M, Q or D line.
//
//   line        the start of the line, for the text of the words
//   element     names the element in an error: `a MOSFET`
//   full_nodes  the largest usual node count: 4 for M and Q, 2 for D
//
// The model name is the last word that does not start as a number and gives
// a value, so node names can be numbers (`M1 1 2 3 4 nch`). The words after it
// are numbers: with at most one scale factor, or, after `full_nodes` nodes,
// with other letters (`2umos`, letters ignored). Any other word (`2n7002`,
// `5vnmos` before `full_nodes`) is a model name that starts with a digit: an
// error. On a MOSFET line `OFF` and a lone `+` take a place, `2u*1` is an
// expression, and after `full_nodes` nodes a word that starts with a number is
// that number (`plain_word`).
// Rules measured on HSPICE: golden/NOTES.md, "Elements: MOSFET, diode and BJT".
//
// False with the error in `failure`. `out` has the nodes and the model name then
// too, unless no word can be the model name.
bool split_model(const Cursor& c, const std::vector<Span>& words, std::string_view element,
                 bool is_mosfet, std::size_t full_nodes, ModelSplit& out, Failure& failure);

} // namespace spice
