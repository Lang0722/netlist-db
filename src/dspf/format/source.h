// What the load holds of a `*|NET` block (`DspfNet`), and of a file to
// read it again (`Source`).
#pragma once

#include <cstdint>
#include <string>

#include "deck/file_stamp.h"
#include "dspf/format/block.h"
#include "dspf/format/facts.h"
#include "dspf/format/lines.h"

namespace spice::dspf {

// One `*|NET` block, as the load holds it
struct DspfNet {
    std::string name; // as the DSPF writes it
    bool has_total_cap = false;
    double total_cap = 0;
    Sum r;
    Sum c;
    std::uint32_t pins = 0;  // `*|P` and `*|I` records
    std::uint32_t index = 0; // in the file
    LineStart at;            // where its `*|NET` line starts
    // Over the held size: its R and C were counted with no connectivity
    // check.
    bool unchecked = false;
    // Records past the held size: counted (in `pins`, but for `*|S`), not
    // read.
    std::uint32_t records_past_limit = 0;
};

DspfNet held_net(const BlockBuf& block);

struct ReadError {
    // The file is not the one that the read started with or the load read;
    // else it could not be read, and `message` says why.
    bool changed = false;
    std::string message;

    std::string text() const;
};

// A DSPF file as the load read it, to read it again
struct Source {
    std::string path;
    FileStamp stamp; // from before the first pass of the load
    FileFacts facts;

    // Fails when the file is not the one the load read, or is gone. Asked between the two passes
    // of the load and for each read again: the places that the load holds are of that file alone
    bool check(ReadError& error) const;
    // The same, and then its lines
    bool lines_at(LineStart at, Ahead ahead, Lines& lines, ReadError& error) const;
};

} // namespace spice::dspf
