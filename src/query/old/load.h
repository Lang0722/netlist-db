// The load of a deck: parse, lower into the query model, attach included DSPF
// blocks, analyse the hierarchy, and attach the `.option sim_dspf` files.
#pragma once

#include <string>
#include <vector>

#include "query/old/model.h"
#include "spice/parser.h"

namespace spice::query::old {

struct LoadOptions {
    std::string path; // the top file of the deck
    // The root definition for a deck of definitions alone: a plain name is the
    // active top-level definition, else the one active nested definition of
    // that name; `outer>cell` names a nested one.
    bool has_top = false;
    std::string top;
    std::vector<LibOverride> lib_overrides; // another corner
    TitleLine title_line = TitleLine::Auto; // how line 1 of the top file is read
    // Texts in place of files (an editor's open documents); empty: read the
    // disk. The top file, `.lib` sections and included DSPF files are always
    // read from the disk.
    SupplyText texts;
};

struct LoadError {
    enum class Kind {
        Io,         // the top file cannot be read
        NoTopLevel, // `LoadOptions::top` names no definition, or several
    };
    Kind kind = Kind::Io;
    std::string message;
};

// Builds `db` from the deck of `options`. Statement errors become diagnostics;
// the load fails only for an unreadable top file or a bad `options.top`.
bool load(const LoadOptions& options, Database& db, LoadError& error);

} // namespace spice::query::old
