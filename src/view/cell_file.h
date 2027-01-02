// Writes cells of a netlist to a file of their own, for a testbench that simulates only them.
#pragma once

#include <string>
#include <vector>

#include "view/navigator.h"

namespace spice::view {

// Writes the cells of the levels `paths` to `file`, as a netlist of its own: a testbench includes
// it and simulates them alone. In it are the cells that these use, and what the netlist has for all
// levels: parameters, options, models, global nets. The top level, the analyses, the outputs and
// all other cells are left out: of a netlist with a million lines, a simulator reads those that
// count.
//
// The lines are copied as they are on the disk, byte by byte, so an encrypted text stays one that
// HSPICE can read. A file with models is not copied but included, by its full path, and so is each
// section of a library.
//
//     {"instances": [{"path", "cell", "params": [{"name", "value" or "text", "warm": it depends on
//     the temperature, "random": on the
//      run of a Monte Carlo analysis}]}]: what each line of an instance has to have, so that the
//      cell is the same one there (Parameters::alone), "replaced": there was a file before,
//      "lines": how many it has now, "cells": how many others are in it, "included": [the files
//      that it includes; `models.lib tt`], "missing": [the cells, models and files that are used
//      and cannot be seen here], "left": [`.mosra`, `.connect vss vddx`: commands that are not in
//      it, beside those that each testbench has itself]}
//
// The folder is made if it is not there. A file that is there is only replaced if it is one of
// these, nobody has changed it since, and it is none of the netlist that is open.
std::string write_cell(Navigator& of, const std::vector<std::string>& paths,
                       const std::string& file);

} // namespace spice::view
