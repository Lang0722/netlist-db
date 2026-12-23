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

// Whether a value of a card of `type` can be a list, or a word that is no parameter
// (`modeltype=rlgc`): decks `wline_two`, `wline_forms`, `sline_fqmodel`
bool takes_lists_and_words(ModelType type);

// `.data name pname1 pname2 ...` with its rows, or `.data name MER|LAM` with
// its `FILE=` items. The block goes up to the next command, which can be a
// `.enddata`, and its lines need no `+` (decks `data_no_enddata*`). Fails with
// a syntax error where the name, the first parameter name or the files lack,
// and at a word that is no value.
bool read_data(Cursor& c, Data& data, Failure& failure);

// Where the line of the command after a `.data` block starts in `text`, the
// rest of the `.data` line and the lines after it; its size without one
std::size_t data_end(std::string_view text);

// Appends the `V(node)=value`, `node=value` or `node value` of an `.ic` or
// `.nodeset` line, each with the `subckt=` name of the line
bool read_node_voltages(Cursor& c, std::vector<NodeVoltage>& out);

// `.connect node1 node2`. Unlike the readers above, it reads the end of the
// statement too (what follows the names is part of its error): `c` moves to
// the next statement.
bool read_connect(Cursor& c, Connect& connect, Failure& failure);

} // namespace spice
