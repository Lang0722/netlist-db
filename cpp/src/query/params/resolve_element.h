// The query `resolve_element`: the parameters of an element, each with
// its value and its chain.
#pragma once

#include <string_view>

#include "query/answers.h"
#include "query/model.h"

namespace spice::query {

// The parameters of the element at `path` (a device or an X line), each
// resolved in the scope of the definition that holds the line; the
// overrides of an X line in the scope of the instance that it makes
// (golden `ovr_scope_local`). element_items.h says which parameters a
// line has.
//
// The value of an R, C or L line is its own value times its `scale=`
// (golden `src_delay_scale`, `elem_scale_cl`). The caveats say what else
// HSPICE does with a value: TC1 and TC2 at a temperature other than TNOM,
// a multiplier of zero or less, `.option scale` on a geometric parameter,
// a sweep of a source of the top level, and an override that a definition
// above the new instance beats (GLOBAL, golden `nested_global`): it keeps
// its own value, and the caveat gives the value that the instance uses.
//
// False with an error when the path names no element.
bool resolve_element(const Database& db, std::string_view path, ElementParams& answer,
                     QueryError& error);

} // namespace spice::query
