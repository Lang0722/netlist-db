// The order in which HSPICE reads the lines of a deck: a file from its first
// line, and an included file in place, at the line that includes it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

#include "spice/tree.h"

namespace spice::query {

class DocOrder {
  public:
    using Key = std::pair<std::size_t, std::uint32_t>; // (part, line)

    explicit DocOrder(const Deck& deck);

    // Sorts the lines of the deck in reading order; a file read again keeps
    // the place of its first read. Null or unread: after every line.
    Key key(const SourceFile* file, std::uint32_t line) const;

  private:
    void read(std::uint32_t file);
    void scope(const SourceFile* file, const Scope& scope);

    const Deck& deck_;
    // By file: (first line, part), the parts of the file between its includes
    std::unordered_map<const SourceFile*, std::vector<std::pair<std::uint32_t, std::size_t>>>
        parts_;
    std::size_t next_ = 0;
};

} // namespace spice::query
