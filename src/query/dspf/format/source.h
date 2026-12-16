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
    std::string name; // the net, as the DSPF writes it
    // Its net key (netkey.h), when the deck has the name; else `kNoKey`
    std::uint32_t key = UINT32_MAX - 1;
    bool has_total_cap = false;
    double total_cap = 0;
    Sum r; // its parasitic R and C
    Sum c;
    std::uint32_t pins = 0; // its `*|P` and `*|I` records
    // The net keys of its nodes that the deck has, sorted, each once
    std::vector<std::uint32_t> nodes;
    std::uint32_t index = 0; // in the file
    LineStart at;            // where its `*|NET` line starts
    // It was over the size that is held: its R and C were counted with no
    // connectivity check.
    bool unchecked = false;
    // Its `*|P`, `*|I` and `*|S` records that came once it was over that
    // size: counted (in `pins`, but for `*|S`), not read.
    std::uint32_t records_past_limit = 0;
};

// What the load holds of the block `block`: its name, totals, records,
// index and start (its key and its nodes are for the load to set).
DspfNet held_net(const ReadBlock& block);

// Why a read of a DSPF failed
struct ReadError {
    // The file is not the one that the read started with, or that the
    // load read (its size or its modification time); else the file could
    // not be read, and `message` says why.
    bool changed = false;
    std::string message;

    // The reason, for a message
    std::string text() const;
};

// The size and the modification time of a file: what tells the reads of a
// file apart from a later version of it (the two passes of the load, and
// the reads again on demand, which use the places that the load found).
// It does not see a rewrite of the same size within the resolution of the
// modification time of the file system (a second on some): such a file is
// read as the one that the load read.
struct Stamp {
    std::uint64_t size = 0;
    std::filesystem::file_time_type modified;

    // Sets `stamp` to the stamp of the file `path`. False with the reason
    // in `error` when the file is not there or cannot be read.
    static bool of(const std::string& path, Stamp& stamp, std::string& error);

    // Whether the file `path` is still the one of this stamp (a file that
    // is gone changed); else `error` says why not.
    bool check(const std::string& path, ReadError& error) const;
};

// A DSPF file as the load read it, to read it again
struct Source {
    std::string path;
    Stamp stamp; // the file as the load read it
    FileFacts facts;

    // Opens `lines` to read the file from `at`, when it is the file that
    // the load read.
    bool lines_at(LineStart at, Ahead ahead, Lines& lines, ReadError& error) const;
};

} // namespace spice::query::dspf
