// What the load holds of a `*|NET` block (`DspfNet`), and of a file to
// read it again (`Source`, `Stamp`).
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "query/dspf/format/block.h"
#include "query/dspf/format/facts.h"
#include "query/dspf/format/lines.h"

namespace spice::query::dspf {

// One `*|NET` block, as the load holds it
struct DspfNet {
    std::string name; // as the DSPF writes it
    // netkey.h; `kNoKey` when the deck does not have the name
    std::uint32_t key = UINT32_MAX - 1;
    bool has_total_cap = false;
    double total_cap = 0;
    Sum r;
    Sum c;
    std::uint32_t pins = 0; // `*|P` and `*|I` records
    // Net keys of the nodes that the deck has, sorted, each once
    std::vector<std::uint32_t> nodes;
    std::uint32_t index = 0; // in the file
    LineStart at;            // where its `*|NET` line starts
    // Over the held size: its R and C were counted with no connectivity
    // check.
    bool unchecked = false;
    // Records past the held size: counted (in `pins`, but for `*|S`), not
    // read.
    std::uint32_t records_past_limit = 0;
};

// The key and the nodes are for the load to set.
DspfNet held_net(const ReadBlock& block);

struct ReadError {
    // The file is not the one that the read started with or the load read;
    // else it could not be read, and `message` says why.
    bool changed = false;
    std::string message;

    std::string text() const;
};

// What tells a file apart from a later version of it, between the two
// passes of the load and the reads again on demand. A rewrite of the same
// size within the file system's time resolution is not seen.
struct Stamp {
    std::uint64_t size = 0;
    std::filesystem::file_time_type modified;

    static bool of(const std::string& path, Stamp& stamp, std::string& error);

    // A file that is gone changed
    bool check(const std::string& path, ReadError& error) const;
};

// A DSPF file as the load read it, to read it again
struct Source {
    std::string path;
    Stamp stamp;
    FileFacts facts;

    // Fails when the file is not the one the load read
    bool lines_at(LineStart at, Ahead ahead, Lines& lines, ReadError& error) const;
};

} // namespace spice::query::dspf
