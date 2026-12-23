// A path through the levels that an included DSPF flattens (golden/NOTES.md,
// "Hierarchical DSPF names"; a reading of this tool, not probed in HSPICE).
//
// Such a DSPF names the devices and nets of the levels below by paths joined
// by its divider (`MXB0/XI0/MN1`), so a path such as `xtop.xb0.xi0.mn1` names
// no element as written. The path as written comes first; then, from the
// deepest `.` to the root, an instance whose netlist a DSPF is:
//   1. the rest of the path joined by its divider, the longest run of names
//      first, as written, then with the element letter in front
//      (`xtop.mxb0/xi0/mn1`); a shorter run must end at an X line that the
//      path goes on through;
//   2. for PathWant::Instance, the names of that instance that start with
//      the rest so joined (`xtop.xb0`: the names `xb0/...` of `xtop`);
//   3. a parasitic line of the DSPF named by the rest (`xtop.r1`), at the
//      deepest instance that the path names.
#pragma once

#include <string_view>

#include "hier/path.h"

namespace spice::dspf {

class DspfFiles;

// `PathFinder::find`, then these readings (FoundPath::flat)
bool find_path(PathFinder& paths, DspfFiles& files, const SubcktDef* root, std::string_view path,
               PathWant want, FoundPath& found, PathError& error);

} // namespace spice::dspf
