// The forms of lines that HSPICE rejects, and that the load reports.
#pragma once

#include <string>

#include "query/model.h"

namespace spice::query {

// Whether the `m` of the element `e`, among its parameters `params`, is a
// number that is zero or less; `text` is then the number as the deck
// writes it, with its sign. `m` is the Sym of the name `m`. An expression
// is not evaluated here.
//
// HSPICE rejects such an R line or X line on an instance path; the other
// types that have a multiplier (C, L, M, Q, D) get the same check.
bool m_not_positive(const Database& db, const Element& e, View<ParamDef> params, Sym m,
                    std::string& text);

} // namespace spice::query
