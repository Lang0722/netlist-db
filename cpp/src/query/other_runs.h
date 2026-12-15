// What the `.alter` blocks change. The answers describe the first run; a
// caveat names each block that changes what an answer shows.
#pragma once

#include <string>
#include <vector>

#include "query/model.h"

namespace spice::query {

// The caveat of each `.alter` block that defines `def` again
std::vector<std::string> def_alter_caveats(const Database& db, DefId def);

// The caveat of each `.alter` line that changes the element named `name`
// of `holder`
std::vector<std::string> elem_alter_caveats(const Database& db, DefId holder, Sym name);

} // namespace spice::query
