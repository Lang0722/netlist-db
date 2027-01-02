// Reads a netlist for the questions of a designer (view/navigator.h): also one whose models and
// cells are in other files, and one with texts that are not saved yet.
#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "query/session.h"

namespace spice::view {

// Texts that are read in place of files: the path of the file, which need not exist, and that of
// the file with its text (LoadOptions::stand_ins)
using Texts = std::vector<StandIn>;

// Reads the netlist `options.path`, and `more`: files that hold cells or models which it uses and
// does not have. Only those are taken from them, with what they use in turn, and no element,
// command or cell beside. null: the netlist cannot be read
std::unique_ptr<query::Session> load(query::LoadOptions options,
                                     const std::vector<std::string>& more,
                                     query::LoadError& error);

} // namespace spice::view
