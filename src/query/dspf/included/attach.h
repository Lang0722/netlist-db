// An included DSPF at the load, after the parser read it (read.h):
// `attach_included` gives each block to the definitions that hold it.
#pragma once

#include <cstdint>
#include <vector>

#include "query/dspf/included/read.h"
#include "query/model.h"

namespace spice::query::dspf {

struct IncludedFile {
    std::uint32_t file = 0; // in `Database::files`
    IncludedRead read;
};

// Gives each block, and its parasitic counts, to every definition that the
// lines of its file were lowered into. `file_defs`: by file, the
// definitions of its top-level lines (one per place that includes it). Runs
// before the hierarchy analysis, which counts parasitics apart from
// devices, and before any query, since it interns the block names.
void attach_included(Database& db, std::vector<IncludedFile> files,
                     const std::vector<std::vector<DefId>>& file_defs, std::vector<Diag>& diags);

} // namespace spice::query::dspf
