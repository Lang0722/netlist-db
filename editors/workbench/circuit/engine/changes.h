#pragma once

#include <string>

#include "navigator.h"

namespace view {

// What is different in `now`, a later version of the netlist `was`: by cells, elements and nets, not by lines of text.
//
// Cells are compared with those of the same name, and so are the elements in them. A net is known by the pins that are on
// it: another name alone is no change. Nor are drain and source of a transistor that are exchanged, a number that is written
// in another way (`2u`, `2000n`), and an `m=1` that only one version writes.
//
//     {"cells": [{"cell", "was"?, "definition", "path", "wasPath", "copies",
//                 "rows": [{"is": "changed" | "new" | "gone" | "renamed", "element", "was"?, "kind", "about", "line"?, "file"?,
//                           "of"?: [was, now], "values"?: [[name, was, now]], "pins"?: [[pin, was, now, isNow?]], "layout"?: true,
//                           "given"?: {name: value}}],
//                 "count": number of rows, "ports"?: {"new", "gone", "renamed", "order"}, "defaults"?: [[name, was, now]],
//                 "nets"?: [["", was, now]]}],
//      "new": [{"cell", "definition", "path", "copies"}], "gone": [{"cell", "path"}], "same": number of cells,
//      "params": [[name, was, now]], "lines": [[was, now]]}
//
// (an empty text: the version does not have it. "was" is also there when only the case of the letters is another one. "given" is
// for a new element: its values as they are written, also formulas, without those of the layout. A list, such as the waveform of a
// source, is one value, with a blank between its entries and none in them: `'vh / 2'` is `vh/2`. "nets" are those inside of the cell
// that have another name, or are in one version only. So `now` of a pin can be the name that another net had in `was`; "isNow" is
// what the net of `was` is called now, if that is another name)
std::string changes(const Navigator& was, const Navigator& now);

} // namespace view
