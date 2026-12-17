// The answer `element_info`: one element by its instance path, as written.
#pragma once

#include <string_view>

#include "query/answers.h"
#include "query/session.h"

namespace spice::query {

// One device or X line by its path from the root (`x1.x2.m3`, any case)
bool element_info(const Session& session, std::string_view path, ElementInfo& answer,
                  QueryError& error);

} // namespace spice::query
