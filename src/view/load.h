#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "query/session.h"

namespace spice::view {

// Texts that are read in place of files: the path of the file, which need not exist, and that of
// the file with its text
using Texts = std::vector<StandIn>;

// Reads `files`: a netlist, and files that hold cells or models which it uses and does not have.
// Only those are taken from them, with what they use in turn, and no element, command or cell
// beside. null: the netlist cannot be read
std::unique_ptr<query::Session> load(const std::vector<std::string>& files, const Texts& texts,
                                     query::LoadError& error);

} // namespace spice::view
