// Values: a number, an expression in quotes, or an expression without
// quotes with its groups in parentheses; and the value after the `=` of
// `key=value`, which reads more forms.
//
// The forms
//
// A value (`read_value`) is a number with its scale (`1k`), an expression
// in `'...'` or `"..."`, or an expression without quotes (`read_formula`):
// formula characters, a `$` in a name, and groups in parentheses.
//
// After the `=` of `key=value` (`read_assigned_value`), a value can also be:
//   - an expression without quotes whose groups hold spaces:
//     `max(1k, 3k)`, `(1+2)*1k`;
//   - a call of agauss, gauss, aunif, unif, limit or str, whose arguments
//     can hold quotes: `agauss(0,0,'2*p')`;
//   - a list of numbers: `tc=0,0`;
//   - a conditional value: parts joined by operators with no space between
//     them: `a>b?1:2`, `(a>b)?1u:2u`, `a<=b&&!c`.
//
// Where a value ends
//
// At the first character that its form does not read: a space outside
// parentheses, a `,`, a lone `=`, a quote that starts no quoted form, a
// `$` after a number (a comment), or the end of the line.
//
// HSPICE P-2019.06 was measured for each of these rules; the decks are in
// `golden/` and `scripts/hspice_kit/`, and the Rust parser
// (`src/parser/tokens/values.rs`) names the deck of each rule.
#pragma once

#include <cstddef>
#include <string_view>

#include "scan/cursor.h"
#include "spice/tree.h"

namespace spice {

// An expression without quotes: formula characters and groups in
// parentheses after them, such as `agauss(1k,0.1k,3)` or `2*(a+b)`. A
// group has no spaces, quotes or `$` in it, except at the end of a line,
// where it goes on on the next `+` line.
bool read_formula(Cursor& c, Span& text);

// An expression without quotes after the `=` of `key=value`. Unlike in
// `read_formula`, a group can hold spaces, and it closes on its line.
bool read_assigned_formula(Cursor& c, Span& text);

// An expression in `'...'`: the text between the quotes. It fails when the
// text has a `{` or a `}`, as HSPICE rejects them.
bool read_quoted_expr(Cursor& c, Span& text);

// A value: see "The forms" above.
bool read_value(Cursor& c, Value& value);

// A value after a `=`, without the lists of numbers.
bool read_group_value(Cursor& c, Value& value);

// A value after a `=`: see "The forms" above. A list of numbers (`TC=0,0`)
// is kept as one expression.
bool read_assigned_value(Cursor& c, Value& value);

// The conditional value at `c`, when it has an operator outside
// parentheses: `(a>b)?1u:2u`, `!a`. It fails for a value with no operator,
// such as `(2u + 3u)`.
bool read_conditional_value(Cursor& c, Value& value);

// The offset of the first operator of a conditional value outside
// parentheses in `text`, a value without quotes, or kNotFound.
std::size_t conditional_operator_at(std::string_view text);

// The length of the `( ... )` group at the start of `s` (which starts with
// `(`), or kNotFound when it holds a quote or does not close on its line.
std::size_t balanced_group_len(std::string_view s);

} // namespace spice
