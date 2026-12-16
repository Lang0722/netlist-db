// The dot commands that become records: the text after the command name
// of `.model`, `.data`, `.ic`, `.nodeset` and `.connect`.
#pragma once

#include <vector>

#include "failure.h"
#include "scan/cursor.h"
#include "spice/tree.h"

namespace spice {

// `.model name type [key=value ...]`. The parameters can be in parentheses
// and separated by commas; there can be none (`.model dmod d`). A line
// that lacks its name or its type fails with a syntax error at the place
// where the word should stand.
bool read_model(Cursor& c, Model& model, Failure& failure);

// `.data name pname1 pname2 ...` with its rows of values, or
// `.data name MER|LAM` with its `FILE=` items, up to `.enddata`. The rows
// can be `+` lines or, in a block that ends with `.enddata`, plain lines.
// A statement that does not read fails with a syntax error at the place
// of what lacks: the name, the first parameter name, the files.
bool read_data(Cursor& c, Data& data, Failure& failure);

// The node voltages of an `.ic` or a `.nodeset` line: `V(node)=value`,
// `node=value` or `node value`, each with the `subckt=` name of the line.
// The found voltages are added to `out`.
bool read_node_voltages(Cursor& c, std::vector<NodeVoltage>& out);

// `.connect node1 node2`: exactly two node names and nothing after them.
// Unlike the readers above, it reads the end of the statement itself (what
// follows the names is part of its error): `c` moves to the next statement.
bool read_connect(Cursor& c, Connect& connect, Failure& failure);

} // namespace spice
