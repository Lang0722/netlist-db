// The words before the parameters of an M, Q or D line: which are the
// nodes, which is the model name, and which are the numbers after it.
#pragma once

#include <string_view>
#include <vector>

#include "failure.h"
#include "messages.h"
#include "scan/cursor.h"
#include "spice/tree.h"

namespace spice {

struct ModelSplit {
    std::vector<Span> nodes;
    Span model;
    std::vector<TextValue> positional; // the numbers after the model name
};

// Splits `words`, the words before the parameters of an M, Q or D line,
// into the nodes, the model name and the numbers after the model name.
//
//   line        the start of the line, to look at the text of the words
//   element     names the element in an error: `a MOSFET`
//   names       the names of the numbers; kNoNames for a MOSFET
//   full_nodes  the largest usual node count: 4 for M and Q, 2 for D
//
// The model name is the last word that does not start as a number and
// gives a value (see `gives_no_value`), so node names can be numbers:
// `M1 1 2 3 4 nch`. The words after it are the values of `names`, in that
// order:
//
//   - one number with at most one scale factor: `2u`, `1e-6`, `0.5`;
//   - a number with other letters after it (`2umos`: HSPICE ignores the
//     letters), but only after `full_nodes` nodes. Else it can be the
//     model name, and a model name that starts with a digit is an error
//     (`5vnmos`).
//
// Any other word there (`2n7002`) is a model name that starts with a
// digit: an error. More values than `names` are an error too.
//
// A MOSFET (no `names`) reads any number of values, and more forms: `OFF`
// and a lone `+` take a place, a number with an operator after it (`2u*1`)
// is an expression, and after `full_nodes` nodes any other word that
// starts with a number is that number (see `plain_word`).
bool split_model(const Cursor& line, const std::vector<Span>& words, std::string_view element,
                 messages::Names names, std::size_t full_nodes, ModelSplit& out,
                 Failure& failure);

} // namespace spice
