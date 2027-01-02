// What is different in the circuit from another version of its netlist.
#pragma once

#include <string>
#include <vector>

#include "spice/parser.h"
#include "view/navigator.h"

namespace spice::view {

// What is different in `now`, a later version of the netlist `was`: by cells, elements and nets,
// not by lines of text.
//
// Cells are compared with those of the same name, and so are the elements in them. A net is known
// by the pins that are on it: another name alone is no change. Nor are drain and source of a
// transistor that are exchanged, a number that is written in another way (`2u`, `2000n`), and an
// `m=1` that only one version writes.
//
//     {"cells": [{"cell", "was"?, "definition", "path", "wasPath", "copies",
//                 "rows": [{"is": "changed" | "new" | "gone" | "renamed", "element", "was"?,
//                 "kind", "about", "line"?, "file"?,
//                           "of"?: [was, now], "values"?: [[name, was, now]], "pins"?: [[pin, was,
//                           now, isNow?]], "layout"?: true, "on"?: [[pin, net]], "given"?: {name:
//                           value}}],
//                 "count": number of rows, "real": of those that are more than another name or
//                 other values of the layout, and one more if the cell itself has other pins or
//                 parameters, "ports"?: {"new", "gone", "renamed", "order"}, "defaults"?: [[name,
//                 was, now]], "nets"?: [["", was, now]]}],
//      "new": [{"cell", "definition", "path", "copies"}], "gone": [{"cell", "path"}], "same":
//      number of cells, "inside": {cell: how much is different in it and in all below it, by
//      "real"}, "params": [[name, was, now]], "lines": [[was, now]]}
//
// (an empty text: the version does not have it. "was" is also there when only the case of the
// letters is another one. "on" is for an element that is new or gone: its nets, if it has no more
// than 8 pins. "given" is for a new one: its values as they are written, also formulas, without
// those of the layout. A list, such as the waveform of a source, is one value, with a blank between
// its entries and none in them: `'vh / 2'` is `vh/2`. "nets" are those inside of the cell that have
// another name, or are in one version only. So `now` of a pin can be the name that another net had
// in `was`; "isNow" is what the net of `was` is called now, if that is another name)
//
// What is in a `.lib` section does not count: it is that of the PDK, which can be another one
// there. `texts`: one of the two was read with these in place of files. So these files are written
// by the person, and their sections count
std::string changes(const Navigator& was, const Navigator& now,
                    const std::vector<StandIn>& texts = {});

} // namespace spice::view
