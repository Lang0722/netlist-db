// The answer `instances_of`: the X lines that bind to a definition, or that call
// a subckt with no definition.
#pragma once

#include <string_view>

#include "query/answers.h"
#include "query/session.h"

namespace spice::query {

// The X lines that bind to `name` on some path from the root, or, in a
// definition that no path reaches, where it is written (0 copies); by the
// definition that holds them (the top level first, then in the order of
// `all_definitions`), then in netlist order. When no definition has the name,
// the X lines that call it.
bool instances_of(const Session& session, std::string_view name, const Page& page,
                  Paged<InstanceRef>& answer, QueryError& error);

} // namespace spice::query
