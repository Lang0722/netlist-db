// The overview of a loaded deck (`summary`) and the pages of its
// diagnostics (`diagnostics`).
#pragma once

#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/model.h"

namespace spice::query {

struct LevelFilter {
    bool all = true;
    Level level = Level::Error; // when not `all`
};

// `error`, `warning` or `info`, in any letter case
bool read_level(std::string_view text, LevelFilter& filter, QueryError& error);

Summary summary(const Database& db);

// The diagnostics that `filter` keeps, in the order they were made: the load's
// in deck order, then the hierarchy analysis's, then the rejected forms
// (rejects.h), then `hierarchy_too_large`. Fails only for a bad cursor.
bool diagnostics(const Database& db, const LevelFilter& filter, const Page& page,
                 Paged<DiagnosticRow>& answer, QueryError& error);

} // namespace spice::query
