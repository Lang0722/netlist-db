// The query `element_info`: one element by its instance path, as written.
#pragma once

#include <string_view>

#include "query/answers.h"
#include "query/old/model.h"

namespace spice::query::old {

// One device or X line by its path from the root (`x1.x2.m3`, any case)
bool element_info(const Database& db, std::string_view path, ElementInfo& answer,
                  QueryError& error);

} // namespace spice::query::old
