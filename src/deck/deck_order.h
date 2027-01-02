// The last step of loading a deck: from the files in the order the threads
// read them to a Deck that depends on the deck alone.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "deck/file_read.h"
#include "deck/paths.h"
#include "spice/tree.h"

namespace spice {

struct LoadedFile;

// Where an include line leads
struct LoadedInclude {
    LoadedFile* file = nullptr;
    IncludePath where; // where the line found it
};

struct ReadFailure {
    bool no_section = false; // the file was read but has no such `.lib` section
    std::string reason;      // else: the error of the system
};

// A file of the deck, or a `.lib` section of one, as the loader holds it. Once
// every file is loaded, nothing of it changes but what `put_in_deck_order`
// does.
struct LoadedFile {
    std::string name;    // FileRead::name
    std::string path;    // as the line spells it that claimed the file
    std::string section; // empty: the whole file
    bool is_top = false;

    // One of the two: parsed now, or taken over from ParseOptions::before.
    // Neither for a file that cannot be read. (A top file is there then, with
    // the error)
    std::shared_ptr<SourceFile> parsed;
    std::shared_ptr<const SourceFile> kept;
    std::shared_ptr<const FileRead> read;
    std::optional<ReadFailure> failure;
    std::vector<LoadedInclude> includes; // of its include lines, in the order of the text

    std::uint32_t place = IncludeResult::kNoFile; // in Deck::files

    const SourceFile& source() const { return parsed != nullptr ? *parsed : *kept; }
    // Why it cannot be read, for who names it `shown`
    Diagnostic error(const std::string& shown) const;
};

// Makes the Deck, the same with any number of threads and with any
// ParseOptions::before:
// - Deck::files in deck order: a top file, then each file it includes right
//   before the files that one includes, then the next top file. A file
//   included more than once stands at its first place.
// - A file has the path of the first line that includes it (two lines can
//   spell one file's path in two ways).
// - Deck::includes in file order, then line order.
// - Each include line of a file that cannot be read has the error, with its
//   own place and path. Such a file is not in Deck::files unless it is a top
//   file.
Deck put_in_deck_order(const std::vector<LoadedFile*>& top_files);

} // namespace spice
