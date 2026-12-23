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
bool read_resistor(Cursor& c, Passive& r, Failure& failure);
bool read_capacitor(Cursor& c, Passive& cap, Failure& failure);
bool read_inductor(Cursor& c, Passive& l, Failure& failure);

// source.cc
bool read_voltage_source(Cursor& c, Source& v, Failure& failure);
bool read_current_source(Cursor& c, Source& i, Failure& failure);
bool read_port(Cursor& c, Source& p, Failure& failure);

// multiport.cc: a T, U, W, S, B or N line, or an L line of which `has_more_inductors` is
// true, by the letter of `e.name`
bool has_more_inductors(Cursor c);
bool read_multiport(Cursor& c, Multiport& e, Failure& failure);

// mosfet.cc
bool read_mosfet(Cursor& c, Mosfet& m, Failure& failure);

// model_element.cc
bool read_bjt(Cursor& c, ModelElement& q, Failure& failure);
bool read_jfet(Cursor& c, ModelElement& j, Failure& failure);
bool read_diode(Cursor& c, ModelElement& d, Failure& failure);

// subckt_call.cc
bool read_subckt_call(Cursor& c, SubcktCall& x, Failure& failure);

// controlled.cc: `source.kind` is set ('E', 'F', 'G' or 'H')
bool read_controlled_source(Cursor& c, ControlledSource& source, Failure& failure);

// mutual.cc
bool read_mutual_inductor(Cursor& c, MutualInductor& k, Failure& failure);

} // namespace spice
