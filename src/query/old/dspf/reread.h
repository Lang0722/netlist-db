// The lines of an included DSPF, read again from the file when a query
// needs them. Each read streams the blocks a block at a time, keeps only
// what it looks for, and reads every included DSPF of the definition in
// load order; the file must be the one that the load read.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/old/dspf/files.h"
#include "query/old/model.h"
#include "text/name_set.h"

namespace spice::query::old::dspf {

struct NamedLine {
    const IncludedDspf* dspf = nullptr; // null when no line has the name
    std::uint32_t line = 0;             // of the file
    RcLetter letter = RcLetter::R;
    std::string statement; // the line with its `+` lines
    // With no such line, for a "not found" answer
    std::vector<std::string> close;
};

// The first line whose element is `name` (any letter case)
bool parasitic_named(const Database& db, DefId def, std::string_view name, NamedLine& found,
                     QueryError& error);

// Lines `first` to `last` (from 1, inclusive) of the file, without line
// ends, read from the nearest block start before them
bool file_lines(const Database& db, std::uint32_t file, std::uint32_t first, std::uint32_t last,
                std::vector<std::string>& lines, QueryError& error);

} // namespace spice::query::old::dspf
