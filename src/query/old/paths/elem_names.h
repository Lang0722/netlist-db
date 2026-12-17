// The elements of a definition by name, for the walk of an instance path.
// The index is made on the first walk through a definition: a deck has tens
// of millions of element lines, and most definitions are never walked.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "query/old/ids.h"

namespace spice::query::old {

// (model.h includes this file)
struct Database;
struct Def;

constexpr std::uint32_t kNoElem = UINT32_MAX;

// The first line of each name in the first run (HSPICE rejects two lines
// with one name, diagnostic `duplicate_element`)
class ElemNames {
  public:
    ElemNames() = default;
    ElemNames(const Database& db, const Def& def);

    // kNoElem when none. `def`: the definition that the index was made of.
    std::uint32_t find(const Def& def, Sym name) const;
    std::size_t longest() const { return longest_; } // the longest element name

  private:
    // Open addressing with linear probing: a slot holds an element index
    // plus 1, or 0. The size is a power of 2, at most half full.
    std::vector<std::uint32_t> slots_;
    std::size_t longest_ = 0;
};

// Any letter case; kNoElem when none
std::uint32_t element_named(const Database& db, DefId def, std::string_view name);

// An element named by the first `length` bytes of the rest of a path
struct PathCandidate {
    std::size_t length = 0;
    std::uint32_t elem = 0;
};

// The elements named by a prefix of `rest` that ends at a `.` or at the
// end, in line order
std::vector<PathCandidate> path_candidates(const Database& db, DefId def, std::string_view rest);

} // namespace spice::query::old
