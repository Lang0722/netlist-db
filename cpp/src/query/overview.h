// The overview of a loaded deck (`summary`) and the pages of its
// diagnostics (`diagnostics`).
#pragma once

#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/model.h"

namespace spice::query {

// Which diagnostics to answer: those of one level, or of all levels
struct LevelFilter {
    bool all = true;
    Level level = Level::Error; // when not `all`
};

// Sets `filter` to the level that `text` names: `error`, `warning` or
// `info`, in any letter case.
bool read_level(std::string_view text, LevelFilter& filter, QueryError& error);

// An overview: files, definitions, root, `parhier`, diagnostics
Summary summary(const Database& db);

// The diagnostics that `filter` keeps, in this order: those of the load
// in the order of the deck; then those of the analysis of the hierarchy:
// call cycles (and the note that the deck can have more), X lines with no
// visible definition, X lines whose node count is not the port count of
// their subckt, lines with `m` <= 0, lines with the name of an earlier
// line of their definition, each by definition, then the lines of the
// forms that HSPICE rejects (rejects.h), then `hierarchy_too_large` when
// the analysis stopped. Fails only for a bad cursor.
bool diagnostics(const Database& db, const LevelFilter& filter, const Page& page,
                 Paged<DiagnosticRow>& answer, QueryError& error);

// The `.connect` statements of the definition `def`, in the order of the
// deck
std::vector<ConnectStatement> connect_statements(const Database& db, DefId def);

} // namespace spice::query
