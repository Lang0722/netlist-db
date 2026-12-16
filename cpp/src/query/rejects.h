// The forms of lines that HSPICE rejects, and that the load reports.
//
// Parameter resolution finds most of these forms only when a query
// reaches the line; the load checks them once, so that its diagnostics
// name them. The check also reports the `.connect` statements that HSPICE
// rejects (two ports of one definition, ground replaced: connect.h), and
// gives the Warning of a `.connect` statement that names a node that its
// definition does not use, which needs the whole definition.
//
// Each check reads each line once, and only the lines of the first run.
// An L line looks its model card up once for each definition and pair of
// words, so the cost is linear in the input; only an R line whose value
// names a model card (a form that HSPICE rejects) looks its cards up on
// each line.
//
// A line in a definition that no instance path from the root reaches gets
// no diagnostic: HSPICE checks such lines only on instance paths where
// this was probed (golden `elem_m_zero_unused`), and these forms were not
// probed there. The forms that no linear check finds are listed in
// `golden/NOTES.md`, "Known differences".
#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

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

// The numbers of the Errors of `check_forms`, for the note of the
// expanded totals
struct FormCounts {
    std::size_t forms = 0;          // lines of element lines and `.param` statements
    std::size_t connect_ports = 0;  // `.connect` statements of two ports
    std::size_t connect_ground = 0; // `.connect` statements that replace ground
};

// Adds the diagnostics of the forms to `diags`: the Errors, then the
// Warnings `connect_unused`. The Errors come in this order: the top-level
// `.param` statements, then by definition its element lines, then its
// `.connect` statements.
//
// `active`: by definition, whether it is one of the first run that the
// queries use. `on_path(def)`: an instance path from the root reaches the
// definition; only such a definition gets Errors. A Warning
// `connect_unused` is given in every active definition, as the Warnings
// of the forms of `.connect` are (the lowering).
//
// `names`: the checks of undefined names are on. A load Error can skip a
// statement that defines a name (golden `brace_quoted_param`), and the
// load does not read a `.prot` region (PDK files define names there):
// then they are off, so that they do not report a name that the deck
// defines.
FormCounts check_forms(const Database& db, const std::vector<bool>& active, bool names,
                       const std::function<bool(DefId)>& on_path, std::vector<Diag>& diags);

} // namespace spice::query
