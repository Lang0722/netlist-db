// Whole lines of a file that was read, and what they are on the disk. The text in memory is another
// one: without what is encrypted, and always UTF-8.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "spice/tree.h"

namespace spice::view {

// By their place in the text of the file, without the last line break
struct Lines {
    std::size_t start = 0, end = 0;
    std::uint32_t first = 1; // the number of the first one in the file
};

std::uint32_t breaks_in(std::string_view text, std::size_t from, std::size_t to);
// From the statement with the byte `from`, which is in the line `line`, to the end of the line with
// the byte `to`
Lines lines_between(const SourceFile& file, std::size_t from, std::uint32_t line, std::size_t to);
// The statement with the byte `at`
Lines statement_at(const SourceFile& file, std::size_t at, std::uint32_t line);
// With the comments right above, which tell what a cell is and where it comes from
Lines with_comments(const SourceFile& file, Lines lines);

// Calls `f(number, text)` with each line of a file as it is on the disk, without its end, until `f`
// returns false. (It can have more than a hundred megabytes: only one piece of it is in memory.)
// False: the file cannot be read, `error`
bool for_each_line(const std::string& path,
                   const std::function<bool(std::uint32_t number, std::string_view text)>& f,
                   std::string& error);

class OnDisk {
  public:
    explicit OnDisk(const SourceFile& file) : file_(file) {}
    // Adds the lines as they are on the disk, byte by byte. false: they are not those that were
    // read
    bool copy(const Lines& lines, std::string& to);

  private:
    void read();

    const SourceFile& file_;
    std::string bytes_;
    std::vector<std::size_t> starts_; // of each line, and the end of the last one
};

} // namespace spice::view
