// A parasitic element named by an element query. The load does not keep
// the parasitic lines of an included DSPF, so a path that names no element
// of the model is looked for among them (reread.h); the line found is
// lowered alone and kept in the model (kept.h), then read as any element.
#pragma once

#include <string_view>

#include "query/answers.h"
#include "query/old/model.h"
#include "query/old/paths/walk.h"

namespace spice::query::old::dspf {

// walk.h, also to a parasitic line of an included DSPF
bool walk_element(const Database& db, std::string_view path, Walk& walked, QueryError& error);

// Adds to the error of a failed walk what the parasitic lines say of the
// path: that it goes on below a parasitic element, or their close names.
// Returns false.
bool walk_failed(const Database& db, std::string_view path, QueryError& error);

} // namespace spice::query::old::dspf
