// The reading of a path through the levels that an included DSPF flattens.
// Such a DSPF names devices and nets by divider-joined paths (`MXB0/XI0/MN1`),
// so a hierarchical path (`xtop.xb0.xi0.mn1`) names no element as written.
// Readings, in order (the literal one first; not probed in HSPICE):
// 1. The path as written (`walk_literal`).
// 2. From the deepest `.` to the root: an instance whose definition a DSPF
//    flattens, then the rest joined by its divider, longest run first, as
//    written, then in device-letter form (`mxb0/xi0/mn1`); a shorter run must
//    end at an X line the path goes on through. The answer has a caveat.
// 3. For net queries (`flat_scope`): the deepest such instance whose names
//    start with the rest (`xtop.xb0` -> the names `xb0/...` of `xtop`).
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "query/old/paths/walk.h"

namespace spice::query::old {

// Where a path can leave the instances for the names of a definition
struct ScopeCut {
    std::string_view at; // the instance path before it (empty: the root)
    std::size_t rest_at = 0;
};

// At each `.`, the deepest first, then at the root
std::vector<ScopeCut> scope_cuts(std::string_view full);

// A device below X instances is written with its element letter in front
// (`MXB0/XI0/MN1` for `MN1` of `XB0/XI0`). Empty when the last name is empty.
std::string with_device_letter(std::string_view names, std::string_view divider);

// False unless `path` holds the divider and starts with the first letter
// of its last name
bool without_device_letter(std::string_view path, std::string_view divider,
                           std::string_view& rest);

// A scope inside the levels that a DSPF flattens
struct FlatScope {
    Walk walk;          // of the instance whose definition the DSPF flattens
    std::string prefix; // in lower case, ending with the divider (`xb0/`)
    std::string file;   // the DSPF, as answers show it
    std::string def;    // the definition the DSPF is the netlist of

    std::string source() const;
    std::string caveat(std::string_view asked) const;
};

// For a `full` that names no instance
bool flat_scope(const Database& db, std::string_view full, FlatScope& scope);

bool walk_flattened(const Database& db, std::string_view full, Want want, Walk& walked);

// `walk` with no reading through flattened levels
bool walk_literal(const Database& db, std::string_view path, Want want, Walk& walked,
                  QueryError& error);

} // namespace spice::query::old
