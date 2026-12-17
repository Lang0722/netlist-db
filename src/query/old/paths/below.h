// Instance paths below a scope joined by a divider (a DSPF writes
// `XB0/XI0/MN1`). A file has millions of names sharing prefixes: each prefix
// is resolved once, so a name costs one lookup of its prefix and one of its
// last name.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "text/interner.h"
#include "query/old/paths/bind.h"
#include "query/old/paths/elem_names.h"

namespace spice::query::old {

// An instance below the scope, or the scope itself
struct Below {
    BindScope scope;
    std::string path; // lower case, joined by `.`; empty for the scope
};

// The name that fails, and the instance it was looked for in
struct BelowMiss {
    enum class Why : std::uint8_t {
        NoElement,   // the definition has no element of that name
        NotInstance, // the element `elem` is a device, not an X line
        Unbound,     // the X line `elem` has no visible definition on this path
    };
    std::size_t start = 0; // of the name in the path
    std::size_t end = 0;
    std::uint32_t at = 0; // `PathsBelow::level`
    Why why = Why::NoElement;
    std::uint32_t elem = kNoElem;
};

struct BelowElement {
    std::uint32_t at = 0;   // the instance that holds it
    std::uint32_t elem = 0; // in the definition of that instance
};

class PathsBelow {
  public:
    // `divider`: one character
    PathsBelow(const Database& db, BindScope scope, std::string divider);

    // 0: the scope
    const Below& level(std::uint32_t id) const { return levels_[id]; }
    std::size_t size() const { return levels_.size(); }

    // Any letter case; empty: the scope
    bool instance(std::string_view path, std::uint32_t& id, BelowMiss& miss);
    bool element(std::string_view path, BelowElement& found, BelowMiss& miss);

  private:
    struct Known {
        bool found = false;
        std::uint32_t id = 0; // found: the instance
        BelowMiss miss;       // else
    };

    bool step(std::uint32_t at, std::string_view name, std::size_t start, std::uint32_t& made,
              BelowMiss& miss);
    void keep(std::string_view prefix, const Known& known);

    const Database& db_;
    std::string divider_;
    std::vector<Below> levels_; // the scope first
    Interner prefixes_;         // resolved so far, any letter case
    std::vector<Known> known_;  // by Sym of `prefixes_`
};

} // namespace spice::query::old
