// The diagnostics of the hierarchy, as texts: call cycles, X lines with
// no visible definition, port counts, `m` <= 0 and element names given
// twice. The checks (checks.h) decide when to give them.
//
// HSPICE checks a line only on the instance paths. So a line on an
// instance path from the root gets an Error ("HSPICE rejects the deck"),
// and the same line in a definition that no path reaches a Warning.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "query/hier/search.h"
#include "query/model.h"

namespace spice::query {

// The diagnostic of the call cycle `steps` (`a` (`xb`) -> `b` (`xa`) ->
// `a`). `reached`: it is on an instance path from the root.
Diag cycle_diag(const Database& db, const std::vector<CycleStep>& steps, bool reached);

// Why the name that an X line calls, which no subckt defines, can still
// be defined
enum class OtherDefinition {
    None,
    Hdl,       // the first run has a `.hdl` line: a Verilog-A module
    Protected, // a `.prot` region, which is not read, can define the subckt
    Model,     // a visible `.model` card has the name, with a type that HSPICE does not build in
};

// Whether `type` is a type of `.model` card that HSPICE builds in. An X
// line that calls a model of such a type has no definition.
bool is_builtin_model_type(std::string_view type);

// An X line with no visible definition, and where it was checked
struct UnresolvedLine {
    DefId def;              // the definition of the line
    std::uint32_t elem = 0; // the line, in its elements
    // The copies of `def` where the name has no definition, and all its
    // copies
    Copies missing;
    Copies total;
    // The binding nodes of `def` where the name has no definition, and
    // all its binding nodes
    std::size_t failing_contexts = 0;
    std::size_t contexts = 0;
};

// The diagnostic of `line`, on the instance paths from the root. `other`:
// what else can define the name (`model_type`: the type of the card, for
// Model).
Diag unresolved_on_path(const Database& db, const UnresolvedLine& line, OtherDefinition other,
                        Sym model_type);
// The diagnostic of `line`, in a definition that no instance path from
// the root reaches. `alone`: it was checked in a context of its own too
// (see `Searched::alone`).
Diag unresolved_imagined(const Database& db, const UnresolvedLine& line, bool alone);

// The diagnostic of the X line `elem` of `def`, whose node count is not
// the port count of `callee`, the definition that it binds to
Diag port_diag(const Database& db, DefId def, std::uint32_t elem, DefId callee, bool on_path);

// The diagnostic of the element `e` of `def`, whose `m` is `text`, a
// number that is zero or less
Diag m_diag(const Database& db, DefId def, const Element& e, const std::string& text,
            bool on_path);

// The diagnostic of the element line `e` of `def`, which has the name of
// its earlier line `earlier`
Diag dup_element_diag(const Database& db, DefId def, const Element& e, const Element& earlier,
                      bool on_path);

} // namespace spice::query
