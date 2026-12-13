// The last step of loading a deck: from what the threads read, in the
// order they happened to read it, to a Deck that depends on the deck alone.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "deck/paths.h"
#include "spice/tree.h"

namespace spice {

// What the loader knows of one include line
struct LoadedInclude {
    std::uint32_t file = IncludeResult::kNoFile; // an index in LoadedDeck::files
    Pos pos;                                     // the place of the line
    IncludePath where;                           // where the line found its file
};

// Why a file could not be read
struct ReadFailure {
    bool no_section = false; // the file is read, and has no such `.lib` section
    std::string reason;      // else: the error of the system
};

// The files and include lines of a deck, as the loader has them when every
// file is read.
struct LoadedDeck {
    // In the order the threads claimed them. A file that several lines
    // include has the path of the line that claimed it.
    std::vector<std::unique_ptr<SourceFile>> files;
    std::vector<std::uint32_t> top_files;
    std::vector<LoadedInclude> includes; // by Include::request
    // The files that could not be read, by their index
    std::unordered_map<std::uint32_t, ReadFailure> failed;
};

// Makes the Deck. The same deck always gives the same Deck, with any
// number of threads:
//
// - Deck::files is in the order of the deck: the first top file, then the
//   files that it includes, each one right before the files that it
//   includes itself, then the next top file. A file that is included more
//   than once stands at its first place.
// - A file has the path of the first line that includes it, in that order
//   (two lines can spell the path of one file in two ways).
// - Deck::includes has the include lines of the first file, in the order
//   of its lines, then those of the second file, and so on.
//   Include::request follows.
// - Each include line of a file that cannot be read has the error, at its
//   own place and with its own path. Such a file is not in Deck::files,
//   unless it is a top file.
Deck put_in_deck_order(LoadedDeck loaded);

} // namespace spice
