// The texts of the diagnostics of the hierarchy. checks.h decides when to
// give them, and whether as an Error or a Warning.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "query/old/hier/search.h"
#include "query/old/model.h"

namespace spice::query::old {

// "`a` (`xb`) -> `b` (`xa`) -> `a`". `reached`: on an instance path.
Diag cycle_diag(const Database& db, const std::vector<CycleStep>& steps, bool reached);

// Why a name that no subckt defines can still be defined
enum class OtherDefinition {
    None,
    Hdl,       // the first run has a `.hdl` line: a Verilog-A module
    Protected, // a `.prot` region, which is not read, can define the subckt
    Model,     // a visible `.model` card of a type that HSPICE does not build in
};

// An X line that calls a model of a built-in type has no definition
bool is_builtin_model_type(std::string_view type);

// An X line with no visible definition, and where it was checked
struct UnresolvedLine {
    DefId def;
    std::uint32_t elem = 0;
    Copies missing; // the copies of `def` where the name has no definition
    Copies total;
    std::size_t failing_contexts = 0; // binding nodes of `def` with no definition
    std::size_t contexts = 0;
};

// For a line on the instance paths. `model_type`: for Model, the card type.
Diag unresolved_on_path(const Database& db, const UnresolvedLine& line, OtherDefinition other,
                        Sym model_type);
// For a line no instance path reaches. `alone`: see `Searched::alone`.
Diag unresolved_imagined(const Database& db, const UnresolvedLine& line, bool alone);

Diag port_diag(const Database& db, DefId def, std::uint32_t elem, DefId callee, bool on_path);

// `text`: the value of `m`, zero or less
Diag m_diag(const Database& db, DefId def, const Element& e, const std::string& text,
            bool on_path);

Diag dup_element_diag(const Database& db, DefId def, const Element& e, const Element& earlier,
                      bool on_path);

} // namespace spice::query::old
