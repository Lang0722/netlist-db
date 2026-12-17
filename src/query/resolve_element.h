// The answer `resolve_element`: the values of an element, each with its
// chain, as the engine reads the line at its place on the path.
#pragma once

#include <string_view>

#include "query/answers.h"
#include "query/session.h"

namespace spice::query {

// The element `path` (`x1.x2.m3`, any case) from the root
bool resolve_element(const Session& session, std::string_view path, ElementParams& answer,
                     QueryError& error);

} // namespace spice::query
