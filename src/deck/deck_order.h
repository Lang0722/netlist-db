// The last step of loading a deck: from the files in the order the threads
// read them to a Deck that depends on the deck alone.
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
    Pos pos;
    IncludePath where; // where the line found its file
};

struct ReadFailure {
    bool no_section = false; // the file was read but has no such `.lib` section
    std::string reason;      // else: the error of the system
};

// The files and include lines of a deck once every file is read
struct LoadedDeck {
    // In the order the threads claimed them, each with the path of the line
    // that claimed it
    std::vector<std::unique_ptr<SourceFile>> files;
    std::vector<std::uint32_t> top_files;
    std::vector<LoadedInclude> includes;                   // by Include::request
    std::unordered_map<std::uint32_t, ReadFailure> failed; // by file index
};

// Makes the Deck, the same with any number of threads:
// - Deck::files in deck order: a top file, then each file it includes right
//   before the files that one includes, then the next top file. A file
//   included more than once stands at its first place.
// - A file has the path of the first line that includes it (two lines can
//   spell one file's path in two ways).
// - Deck::includes in file order, then line order; Include::request follows.
// - Each include line of a file that cannot be read has the error, with its
//   own place and path. Such a file is not in Deck::files unless it is a top
//   file.
Deck put_in_deck_order(LoadedDeck loaded);

} // namespace spice
