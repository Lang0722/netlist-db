// Instance paths below a scope as another tool writes them: element names
// joined by a divider character (a DSPF writes `XB0/XI0/MN1`), found from
// one instance down through its X lines, each binding as on a walked path
// (bind.h).
//
// The names of a file share their prefixes, and a file has millions of
// names: each prefix of a path is resolved once (`PathsBelow`), so a name
// costs one lookup of its prefix and one of its last name.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/interner.h"
#include "query/paths/bind.h"
#include "query/paths/elem_names.h"

namespace spice::query {

// An instance below the scope, or the scope itself
struct Below {
    BindScope scope;
    // Its instance path below the scope: the element names in lower case,
    // joined by `.` (empty: the scope)
    std::string path;
};

// A path below the scope that names nothing: the name that fails and the
// instance that it was looked for in
struct BelowMiss {
    enum class Why : std::uint8_t {
        NoElement,   // the definition has no element of that name
        NotInstance, // the element `elem` is a device, not an X line
        Unbound,     // the X line `elem` has no visible definition on this path
    };
    // The name: the bytes [start, end) of the path
    std::size_t start = 0;
    std::size_t end = 0;
    std::uint32_t at = 0; // the instance (`PathsBelow::level`) whose definition was searched
    Why why = Why::NoElement;
    std::uint32_t elem = kNoElem;
};

// An element below the scope: the instance that holds it, and its index
// in the definition of that instance
struct BelowElement {
    std::uint32_t at = 0;
    std::uint32_t elem = 0;
};

// A netlist that a layout tool writes without its instances names a
// device with its element letter in front of its path (`MXB0/XI0/MN1` for
// the device `MN1` of `XB0/XI0`). Sets `rest` to `path` (names joined by
// `divider`) without that letter. False when the path holds no divider,
// or when its first letter is not the first letter of its last name.
bool without_device_letter(std::string_view path, std::string_view divider,
                           std::string_view& rest);

// The instances below one scope that the paths of a file name
class PathsBelow {
  public:
    // The paths below the instance `scope`, whose names are joined by
    // `divider` (the text of one character)
    PathsBelow(const Database& db, BindScope scope, std::string divider);

    // The instance `id` (0: the scope)
    const Below& level(std::uint32_t id) const { return levels_[id]; }
    // The number of instances found, with the scope: their ids are the
    // numbers below it
    std::size_t size() const { return levels_.size(); }

    // Sets `id` to the instance that `path` names (any letter case;
    // empty: the scope). False with the name that fails in `miss`.
    bool instance(std::string_view path, std::uint32_t& id, BelowMiss& miss);
    // Sets `found` to the element that `path` names: its last name is an
    // element of the instance that the names before it make. False with
    // the name that fails in `miss`.
    bool element(std::string_view path, BelowElement& found, BelowMiss& miss);

  private:
    // What a prefix of a path names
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
    std::vector<Below> levels_; // the instances found; the scope first
    // The prefixes resolved so far, in any letter case, and what each
    // names, by its Sym
    Interner prefixes_;
    std::vector<Known> known_;
};

} // namespace spice::query
