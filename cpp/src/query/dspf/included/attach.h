// An included DSPF at the load, after the parser read it (read.h):
// `attach_included` gives each block to the definitions that hold it.
#pragma once

#include <cstdint>
#include <vector>

#include "query/dspf/included/read.h"
#include "query/model.h"

namespace spice::query::dspf {

// One included DSPF: its file (an index in `Database::files`) and what
// its read holds
struct IncludedFile {
    std::uint32_t file = 0;
    IncludedRead read;
};

// Attaches the blocks of the included DSPF files `files` to the
// definitions that hold them, counts their parasitics by definition, and
// adds their diagnostics to `diags`. `file_defs`: by file, the
// definitions that its top-level lines were lowered into (one for each
// place that includes it).
//
// A block belongs to every definition that the lines of its file were
// lowered into: a file included in two definitions gives its blocks, and
// counts its parasitics, to both.
//
// It runs before the hierarchy analysis, which counts the parasitics
// apart from the devices, and before any query, because it adds the block
// names that the deck does not have to the names.
void attach_included(Database& db, std::vector<IncludedFile> files,
                     const std::vector<std::vector<DefId>>& file_defs, std::vector<Diag>& diags);

} // namespace spice::query::dspf
