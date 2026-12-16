// A parasitic element named by an element query (`walk_element`): the
// load does not keep the parasitic lines of an included DSPF (files.h),
// so a path that names no element of the model is looked for among them
// (a read of the file, reread.h), and the line found is lowered as the
// load lowers a line (on a parse of that line alone) and kept in the
// model (kept.h). The answers then read it as any element. A path that
// names nothing gets the error of the walk, with the parasitic names
// among its suggestions.
#pragma once

#include <string_view>

#include "query/answers.h"
#include "query/model.h"
#include "query/paths/walk.h"

namespace spice::query::dspf {

// Walks `path` to an element (walk.h). In a deck that includes a DSPF, a
// path that names no element of the model can name a parasitic line of
// the definition of an instance.
bool walk_element(const Database& db, std::string_view path, Walk& walked, QueryError& error);

// Gives `error`, the error of a walk of `path` that failed, what the
// parasitic lines of an included DSPF say of the path: that it goes on
// below a parasitic element, or their close names among the suggestions.
// Returns false, as the walk did.
bool walk_failed(const Database& db, std::string_view path, QueryError& error);

} // namespace spice::query::dspf
