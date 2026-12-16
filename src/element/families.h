// The readers of the element families: each reads the line after the element
// name and fills the element but its name. `line` is the start of the line,
// for the text of its words. On false, `failure` says why and `c` is not at a
// useful place.
#pragma once

#include "failure.h"
#include "scan/cursor.h"
#include "spice/tree.h"

namespace spice {

// rcl.cc
bool read_resistor(const Cursor& line, Cursor& c, Passive& r, Failure& failure);
bool read_capacitor(const Cursor& line, Cursor& c, Passive& cap, Failure& failure);
bool read_inductor(const Cursor& line, Cursor& c, Passive& l, Failure& failure);

// The bare words after the nodes of the R, C or L line `line` (`letter`: `r`,
// `c` or `l`) and the value of the key of its letter (`r=`; not set without
// one), for a reader that needs more than the fields of Passive
void read_rcl_words(std::string_view text, const Passive& line, char letter,
                    std::vector<TextValue>& words, Value& keyword);

// source.cc: `element` is `a voltage source` or `a current source`
bool read_source(const Cursor& line, Cursor& c, std::string_view element, Source& source,
                 Failure& failure);

// mosfet.cc
bool read_mosfet(const Cursor& line, Cursor& c, Mosfet& m, Failure& failure);

// bjt_diode.cc
bool read_bjt(const Cursor& line, Cursor& c, Bjt& q, Failure& failure);
bool read_diode(const Cursor& line, Cursor& c, Diode& d, Failure& failure);

// subckt_call.cc
bool read_subckt_call(const Cursor& line, Cursor& c, SubcktCall& x, Failure& failure);

// controlled.cc: `source.kind` is set ('E', 'F', 'G' or 'H')
bool read_controlled_source(const Cursor& line, Cursor& c, ControlledSource& source,
                            Failure& failure);

// mutual.cc
bool read_mutual_inductor(const Cursor& line, Cursor& c, MutualInductor& k, Failure& failure);

} // namespace spice
