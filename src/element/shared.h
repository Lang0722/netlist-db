// The pieces that several element families read the same way.
#pragma once

#include <string_view>
#include <vector>

#include "failure.h"
#include "scan/cursor.h"
#include "spice/tree.h"

namespace spice {

// A node after its separator; with none there, a syntax error at that place
bool read_node(Cursor& c, Span& node, Failure& failure);

// After the name of an R, C, L, V or I line; can be in parentheses:
// `R1 (a b) 1k`
bool read_two_nodes(Cursor& c, Span& n1, Span& n2, Failure& failure);

// `read_ports_params` with a syntax error where the first node should stand
bool read_nodes_params(Cursor& c, std::vector<Span>& nodes, std::vector<KeyValue>& params,
                       Failure& failure);

// A value with its text as written (a quoted expression with its quotes). A
// word that starts with `*` is not one: ` *` starts a comment.
bool read_text_value(Cursor& c, TextValue& out);

// After the `=` of `key=value` on a V or I line, where a comma ends the value
// (`AC=1,90`)
bool read_text_group_value(Cursor& c, TextValue& out);

// A `=` comes next, after spaces or on a `+` line: the word before it is a key
bool eq_follows(const Cursor& c);

// Positional values and `key=value` parameters in any order, each after a
// separator. Never fails: the lists can be empty.
void read_args(Cursor& c, std::vector<TextValue>& positional, std::vector<KeyValue>& params);

// Sets the error of an R, C, L, V or I line with no value and no parameters
// after its nodes: `R1 a b` (NoValue), or `R1 a b {x}` (BadValue, about the
// word). Returns false.
bool no_value(const Cursor& c, std::string_view element, std::string_view key, Failure& failure);

// A quick test with the result of reading the rest of the statement, so the
// common `R1 a b 1k` reads nothing more: only spaces and a `$` comment follow
// on this line (and on `+ $Y=0.2` lines), and the next line does not start
// with `+`, `*`, `$` or a line break. False when it cannot tell.
bool nothing_follows(std::string_view rest);

// Only letters, digits, `_`, `.` and `:`, the characters of a model name
bool has_model_name_chars(std::string_view word);
// A bare word that can name a model or a parameter: such a word that does not
// start with a digit (`rmod`, `nch.1`)
bool is_name_word(std::string_view word);

// A word of a MOSFET line that takes a place and gives no value: `OFF`, or a
// lone `+` (`1u + 2u` has no W)
bool gives_no_value(std::string_view word);

// HSPICE reads a word that starts with a number as that number: `2n7002` is
// 2n, `2^2` is 2, `2u.5` and `(2u)` are 2u. A number with `*`, `/`, `+` or `-`
// right after it starts an expression (`2u*1`): no plain word.
bool plain_word(std::string_view word, double& number);

} // namespace spice
