// The elements of a definition by name, for the walk of an instance path:
// the elements whose names are prefixes of the rest of the path.
//
// The index of a definition is made on the first walk through it
// (`Database::elem_names`): a deck has tens of millions of element lines,
// and most definitions are never walked.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "query/ids.h"

namespace spice::query {

// model.h, which keeps the indexes, includes this file.
struct Database;
struct Def;

// "No element", where an element is optional
constexpr std::uint32_t kNoElem = UINT32_MAX;

// The elements of the first run of one definition by name: the first line
// of each name (HSPICE rejects two lines with one name, diagnostic
// `duplicate_element`).
class ElemNames {
  public:
    ElemNames() = default;
    // The index of the elements of `def`
    ElemNames(const Database& db, const Def& def);

    // The first line of `def` named `name`, or kNoElem. `def` is the
    // definition that the index was made of.
    std::uint32_t find(const Def& def, Sym name) const;
    // The length of the longest name of an element
    std::size_t longest() const { return longest_; }

  private:
    // An open hash table: a slot holds the index of an element plus 1, or
    // 0. A name is looked for from the slot of its hash on, slot by slot.
    // The size is a power of 2 and at most half of the slots are used.
    std::vector<std::uint32_t> slots_;
    std::size_t longest_ = 0;
};

// The first line of `def` named `name` (any letter case), or kNoElem
std::uint32_t element_named(const Database& db, DefId def, std::string_view name);

// An element whose name is the first `length` bytes of the rest of a path
struct PathCandidate {
    std::size_t length = 0;
    std::uint32_t elem = 0;
};

// The elements of `def` whose name is a prefix of `rest` that ends at a
// `.` or at the end of `rest`, in the order of the lines. Only the
// prefixes up to the longest element name of `def` are looked up.
std::vector<PathCandidate> path_candidates(const Database& db, DefId def, std::string_view rest);

} // namespace spice::query
