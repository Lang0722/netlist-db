// The dot commands that become records: the text after the command name
// of `.model`, `.data`, `.ic`, `.nodeset` and `.connect`, and the values of
// `.temp`.
#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

#include "failure.h"
#include "scan/cursor.h"
#include "spice/tree.h"

namespace spice {

// `.model name type [key=value ...]`: the parameters can be in parentheses,
// separated by commas, or none (`.model dmod d`). A missing name or type is a
// syntax error where the word should stand.
bool read_model(Cursor& c, Model& model, Failure& failure);

// `.data name pname1 pname2 ...` with its rows, or `.data name MER|LAM` with
// its `FILE=` items, up to `.enddata`. Rows can be `+` lines or, in a block
// that ends with `.enddata`, plain lines. Fails with a syntax error where the
// name, the first parameter name or the files lack.
bool read_data(Cursor& c, Data& data, Failure& failure);

// Where the line that closes a `.data` block with `.enddata` starts in `text`,
// the rest of the `.data` line and the lines after it: the first line that
// is a `.data` or an `.enddata` (after spaces, tabs and `+`), when it is the
// `.enddata`; else kNotFound. `.daa` counts as a `.data` here
// (docs/KNOWN_ISSUES.md, item 4), though it is no short form of it (see
// `canonical_command`).
std::size_t enddata_line(std::string_view text);

// Appends the `V(node)=value`, `node=value` or `node value` of an `.ic` or
// `.nodeset` line, each with the `subckt=` name of the line
bool read_node_voltages(Cursor& c, std::vector<NodeVoltage>& out);

// `.connect node1 node2`. Unlike the readers above, it reads the end of the
// statement too (what follows the names is part of its error): `c` moves to
// the next statement.
bool read_connect(Cursor& c, Connect& connect, Failure& failure);

// The values of a `.temp` line, `c` after `.temp`: `75`, `=75`, `'50+25'`,
// a name. A space or a comma ends a value (`50,75` is two), and a `$` right
// after a number starts a comment (`50$room`). Never fails: what does not
// read ends the list.
void read_temp_values(Cursor c, std::vector<Value>& values);

} // namespace spice
