// The pieces that several element families read the same way: the two
// leading nodes, values with their text, positional and `key=value`
// arguments, the quick test for the end of a statement, and the words of a
// MOSFET line that are not plain values.
#pragma once

#include <string_view>
#include <vector>

#include "failure.h"
#include "scan/cursor.h"
#include "spice/tree.h"

namespace spice {

// A node after its separator. A line with no node there fails with a
// syntax error at that place.
bool read_node(Cursor& c, Span& node, Failure& failure);

// The two nodes after the name of an R, C, L, V or I line. The nodes can
// be in parentheses: `R1 (a b) 1k`.
bool read_two_nodes(Cursor& c, Span& n1, Span& n2, Failure& failure);

// The nodes and the `key=value` parameters of an element line
// (`read_ports_params`). A line with no node fails with a syntax error at
// the place where the first one should stand.
bool read_nodes_params(Cursor& c, std::vector<Span>& nodes, std::vector<KeyValue>& params,
                       Failure& failure);

// A value with its text as written (a quoted expression with its quotes).
// A word that starts with `*` is not one: ` *` starts a comment.
bool read_text_value(Cursor& c, TextValue& out);

// The value after the `=` of `key=value` on a V or I line, with its text.
// A comma ends the value there (`AC=1,90`).
bool read_text_group_value(Cursor& c, TextValue& out);

// Whether a `=` comes next, after spaces: the word before it is the key of
// a `key=value` parameter.
bool eq_follows(const Cursor& c);

// Whether the expression `text` of the line at `line` was written in
// quotes.
bool is_quoted(const Cursor& line, Span text);

// Positional values and `key=value` parameters, in any order, each after
// a separator. Never fails: the lists can be empty.
void read_args(Cursor& c, std::vector<TextValue>& positional, std::vector<KeyValue>& params);

// The error of an R, C, L, V or I line with no value and no parameters,
// where `c` is after its nodes: `R1 a b` (NoValue), or a word that is not
// a value, `R1 a b {x}` (BadValue, about that word). Returns false.
bool no_value(const Cursor& c, std::string_view element, std::string_view key, Failure& failure);

// Whether the statement cannot go on after `rest`: only spaces and a `$`
// comment follow on this line, and the next line does not start (after
// spaces) with `+`, `*`, `$` or a line break, which a `+` line can follow.
// `+` lines with only spaces and a comment (`+ $Y=0.2`, as extraction
// tools write) can come first.
//
// It is a quick test with the same result as reading the rest of the
// statement, so that the common `R1 a b 1k` reads nothing more. False when
// it cannot tell.
bool nothing_follows(std::string_view rest);

// A word of a MOSFET line that takes a place and gives no value: `OFF`, or
// a lone `+` (`1u + 2u` has no W).
bool gives_no_value(std::string_view word);

// The number that `word`, a value without quotes on an element line, reads
// as. HSPICE reads a word that starts with a number as that number:
// `2n7002` is 2n, `2^2` is 2, `2u.5` is 2u and `(2u)` is 2u. But a number
// with `*`, `/`, `+` or `-` right after it starts an expression (`2u*1`),
// which is no plain word.
bool plain_word(std::string_view word, double& number);

} // namespace spice
