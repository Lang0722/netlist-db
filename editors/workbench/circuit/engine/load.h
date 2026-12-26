#pragma once

#include <memory>
#include <string>
#include <vector>

#include "query/session.h"

namespace view {

// Reads `files`: a netlist, and files that hold cells or models which it uses and does not have. Only those are taken from
// them, with what they use in turn, and no element, command or cell beside. null: the netlist cannot be read
std::unique_ptr<spice::query::Session> load(const std::vector<std::string>& files, spice::query::LoadError& error);

} // namespace view
