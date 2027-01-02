// What tells whether a file on the disk is still the one that was read: the one rule for everything
// that uses later what it has read of a file.
//
// It is what the disk keeps about a file: which one it is (another one in its place has another
// number), its size, its date, and when it was changed last, which programs do not set. So a file
// that was replaced by one of the same size and the same date is seen, too.
#pragma once

#include <cstdint>
#include <string>

namespace spice {

// Whether something has changed since it was read
enum class Changed : std::uint8_t {
    No,
    // A file was written just before it was read, and can have been written once more in the same
    // tick of the clock of its disk: only to read it again tells
    Maybe,
    Yes,
};

struct FileStamp {
    bool is_there = false;
    // On its disk. (Not on which disk: one in the network is another one each time it is mounted)
    std::uint64_t number = 0;
    std::uint64_t size = 0;
    std::int64_t date = 0, last_change = 0; // nanoseconds since 1970
    bool is_certain = false; // the last change was not just before this was taken: Changed::Maybe

    // Of the file as it is now: what is read from it after this is not older. One that cannot be
    // read is not there
    static FileStamp of(const std::string& path);

    // Whether somebody has written the file from this stamp to the later one `now`, or has put
    // another one in its place
    Changed changed(const FileStamp& now) const;
};

} // namespace spice
