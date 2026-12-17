// The forms of lines that HSPICE rejects, checked once at load so that its
// diagnostics name them (parameter resolution finds most only when a query
// reaches the line). Also the `.connect` statements that HSPICE rejects or
// ignores.
//
// Each check reads each line of the first run once; an L line looks its card
// up once per definition and pair of words, so the cost is linear (only an R
// line whose value names a card, a rejected form, looks up per line).
// A definition that no instance path reaches gets no Error: HSPICE checks such
// lines only on instance paths where probed (golden `elem_m_zero_unused`).
// Forms that no linear check finds: golden/NOTES.md, "Known differences".
#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "query/old/model.h"

namespace spice::query::old {

// Whether the `m` of `e` (`m` is the Sym of the name `m`) is a number <= 0,
// not an expression; `text` is then the number as written, with its sign.
// HSPICE rejects such an R or X line on an instance path; C, L, M, Q and D
// get the same check.
bool m_not_positive(const Database& db, const Element& e, View<ParamDef> params, Sym m,
                    std::string& text);

// The counts of the Errors of `check_forms`, for the note of the expanded totals
struct FormCounts {
    std::size_t forms = 0;          // lines of element lines and `.param` statements
    std::size_t connect_ports = 0;  // `.connect` statements of two ports
    std::size_t connect_ground = 0; // `.connect` statements that replace ground
};

// Adds to `diags` the Errors (top-level `.param` statements, then per
// definition its element lines, then its `.connect` statements), then the
// Warnings `connect_unused`. Only definitions with `on_path(def)` get Errors;
// every `active` one gets the Warnings.
// `names` turns on the checks of undefined names: off when the deck may define
// names the load did not read (a statement skipped by a load Error, golden
// `brace_quoted_param`; a `.prot` region).
FormCounts check_forms(const Database& db, const std::vector<bool>& active, bool names,
                       const std::function<bool(DefId)>& on_path, std::vector<Diag>& diags);

} // namespace spice::query::old
