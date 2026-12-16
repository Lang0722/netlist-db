// The definitions that an included DSPF flattens (`Flattened`, which the
// load records: dspf/included/attach.h), and the reading of a path through
// the levels that they flatten (`walk` after a miss, `flat_scope` for the
// net queries).
//
// A DSPF included as the netlist of a definition names the devices and
// the nets below an instance by their paths joined by its divider
// (`MXB0/XI0/MN1`, `XB0/mid`), so a path asked by the hierarchy they came
// from (`xtop.xb0.xi0.mn1`) names no element. The order of the readings:
//
// 1. The path as written (`walk_literal`). A path that names something is
//    never read otherwise, with the same work as before.
// 2. Else, when the deck includes a DSPF: from the deepest `.` to the
//    root, the part before it that names an instance (or the root) whose
//    definition a DSPF flattens, and the rest as names joined by its
//    divider: the longest run of names first, as written, then with the
//    first letter of its last name in front (`xb0/xi0/mn1` ->
//    `mxb0/xi0/mn1`, the device-letter form of an instance section), then
//    the shorter runs, whose element must be an X line that the rest of
//    the path goes on through. The first reading that names an element is
//    the answer; it names the element as written, with a caveat.
// 3. A scope that is no instance (`flat_scope`, for the net queries): the
//    deepest such instance whose names start with the rest joined by the
//    divider (`xtop.xb0` -> the names `xb0/...` of `xtop`).
//
// A literal `x1.n` and a flattened `x1/n` are both names: the literal one
// is read first. Not probed in HSPICE.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "query/paths/walk.h"

namespace spice::query {

// A place where a path can leave the instances for the names of a
// definition: the instance path before it (empty: the root), and where
// the rest starts
struct ScopeCut {
    std::string_view at;
    std::size_t rest_at = 0;
};

// The cuts of the path `full`: at each `.`, the deepest first, then at
// the root. The readings through a flattened level and the parasitic
// elements of an included DSPF (dspf/element.h) both cut so.
std::vector<ScopeCut> scope_cuts(std::string_view full);

// The device-letter form of an instance section: a device below X
// instances is written with its element letter in front of its path
// (`MXB0/XI0/MN1` for the device `MN1` of `XB0/XI0`). `names` (names
// joined by `divider`) with that letter, the first letter of its last
// name, in front; empty when the last name is empty.
std::string with_device_letter(std::string_view names, std::string_view divider);

// Sets `rest` to `path` (names joined by `divider`) without its device
// letter, when it holds the divider and its first letter is the first
// letter of its last name.
bool without_device_letter(std::string_view path, std::string_view divider,
                           std::string_view& rest);

// A scope inside the levels that a DSPF flattens: the instance whose
// definition it flattens, and the start of the names of the scope there
struct FlatScope {
    Walk walk;          // of the instance; `walk.path` is its path (empty: the root)
    std::string prefix; // in lower case, ending with the divider (`xb0/`)
    // The DSPF, and the definition that it is the netlist of, as answers
    // show them
    std::string file;
    std::string def;

    // The DSPF and where it is, for the texts
    std::string source() const;
    // The caveat of an answer in this scope for the path `asked`
    std::string caveat(std::string_view asked) const;
};

// Sets `scope` to the scope `full`, which names no instance, read as a
// level that a DSPF flattens. False when it is no such level.
bool flat_scope(const Database& db, std::string_view full, FlatScope& scope);

// Sets `walked` to the walk of `full`, which names nothing as written,
// read through the levels that a DSPF flattens: the first reading that
// names an element, with a caveat. False when no reading names one.
bool walk_flattened(const Database& db, std::string_view full, Want want, Walk& walked);

// `walk` (walk.h) for a path as written, with no reading through the
// levels that a DSPF flattens
bool walk_literal(const Database& db, std::string_view path, Want want, Walk& walked,
                  QueryError& error);

} // namespace spice::query
