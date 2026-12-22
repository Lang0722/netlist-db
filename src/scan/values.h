// Values: a number, a quoted expression, or an expression without quotes; and
// the more forms read after the `=` of `key=value`. A value ends at the first
// character its form does not read. Rules measured on HSPICE: golden/NOTES.md,
// "Numbers, units and operators" and "Comments, quotes and continuation lines".
#pragma once

#include <cstddef>
#include <string_view>

#include "scan/cursor.h"
#include "spice/tree.h"

namespace spice {

// The text between `'...'`. Fails on a `{` or `}`, as HSPICE rejects them.
bool read_quoted_expr(Cursor& c, Span& text);

// A number with its scale (`1k`), an expression in `'...'` or `"..."`, or a
// formula
bool read_value(Cursor& c, Value& value);

// `read_assigned_value` without the lists of numbers
bool read_group_value(Cursor& c, Value& value);

// After the `=` of `key=value`, a value can also be:
//   - an expression without quotes whose groups hold spaces: `max(1k, 3k)`;
//   - a call of agauss, gauss, aunif, unif, limit or str, whose arguments
//     can hold quotes: `agauss(0,0,'2*p')`;
//   - a list of numbers, kept as one expression: `tc=0,0`;
//   - a conditional value, parts joined by operators with no space:
//     `a>b?1:2`, `(a>b)?1u:2u`, `a<=b&&!c`.
bool read_assigned_value(Cursor& c, Value& value);

// A value with an operator outside parentheses: `(a>b)?1u:2u`, `!a`; not
// `(2u + 3u)`
bool read_conditional_value(Cursor& c, Value& value);

// In `text`, a value without quotes; or kNotFound
std::size_t conditional_operator_at(std::string_view text);

// What a group in parentheses can hold
enum class Group {
    NoSpaces, // in a value that a space ends: `R1 a b 2*(a+b)`
    Spaces,   // after the `=` of `key=value`: `max(1k, 3k)`
    Quotes,   // spaces, and an argument in quotes: `agauss(0,0,'2*p')`
};

// The length of the group in parentheses at the start of `s`, or kNotFound.
// Every group can go on on a `+` line: HSPICE reads `.param p=max(1k,` /
// `+ 3k)` as 3k.
std::size_t group_len(std::string_view s, Group holds);

} // namespace spice
