#pragma once

#include <string>
#include <string_view>

#include "navigator.h"

namespace view {

// Writes the cell of the level `path` to `file`, as a netlist of its own: a testbench includes it and simulates the cell alone. In it
// are the cells that this one uses, and what the netlist has for all levels: parameters, options, models, global nets. The top level,
// the analyses, the outputs and all other cells are left out: of a netlist with a million lines, a simulator reads those that count.
//
// The lines are copied as they are on the disk, byte by byte, so an encrypted text stays one that HSPICE can read. A file with models
// is not copied but included, by its full path, and so is each section of a library.
//
//     {"cell", "replaced": there was one before, "lines": how many the file has, "cells": how many others are in it,
//      "included": [the files that it includes; `models.lib tt`],
//      "missing": [the cells, models and files that are used and cannot be seen here]}
//
// The folder is made if it is not there. A file that is there is only replaced if it is one of these, nobody has changed it since,
// and it is none of the netlist that is open.
std::string write_cell(Navigator& of, std::string_view path, const std::string& file);

} // namespace view
