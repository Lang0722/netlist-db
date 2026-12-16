// The load of a deck: parse it (the parser gets each included DSPF
// without its parasitic lines, dspf/included/read.h), lower the parse
// tree into the model of the queries (lower/), attach the blocks of the
// included DSPF files, analyse the hierarchy, and attach the `.option
// sim_dspf` files.
#pragma once

#include <string>
#include <vector>

#include "query/model.h"
#include "spice/parser.h"

namespace spice::query {

// What a load reads
struct LoadOptions {
    std::string path; // the top file of the deck
    // The definition to use as the root of the instance paths, for a deck
    // of definitions alone (when `has_top`). A plain name is the active
    // definition of the top level, else the one active nested definition
    // with that name; `outer>cell` names a nested definition.
    bool has_top = false;
    std::string top;
    std::vector<LibOverride> lib_overrides; // another corner
    TitleLine title_line = TitleLine::Auto; // how line 1 of the top file is read
    // The texts that the caller gives in place of files (`SupplyText` in
    // spice/parser.h): an editor gives the text of its open documents, so
    // that the answers are those of the text on the screen. Empty: every
    // file is read from the disk. The top file must be on the disk, and a
    // `.lib` section and an included DSPF are always read from it.
    SupplyText texts;
};

// A deck that cannot be loaded
struct LoadError {
    enum class Kind {
        Io,         // the top file cannot be read
        NoTopLevel, // `LoadOptions::top` names no definition, or several
    };
    Kind kind = Kind::Io;
    std::string message;
};

// Parses the deck of `options` and the files that it includes, and builds
// `db`. The errors of statements become diagnostics of `db`; the load
// fails (false, with `error`) only for a top file that cannot be read or
// a bad `options.top`.
bool load(const LoadOptions& options, Database& db, LoadError& error);

} // namespace spice::query
