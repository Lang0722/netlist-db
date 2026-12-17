// The query `resolve_element`: the parameters of an element, each with
// its value and its chain.
#pragma once

#include <string_view>

#include "query/answers.h"
#include "query/old/model.h"

namespace spice::query::old {

// The parameters of the element at `path` (a device or an X line), resolved
// in the scope of the definition that holds the line; the overrides of an X
// line in the scope of the new instance (golden `ovr_scope_local`). An R, C
// or L value is times its `scale=` (golden `src_delay_scale`,
// `elem_scale_cl`). An override beaten from above (GLOBAL, golden
// `nested_global`) keeps its own value; its caveat gives the one the
// instance uses. False with an error when the path names no element.
bool resolve_element(const Database& db, std::string_view path, ElementParams& answer,
                     QueryError& error);

} // namespace spice::query::old
