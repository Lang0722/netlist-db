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

// The caveats of the analyses of the first run that sweep the name `name`
// (a parameter, a source, `temp`): the answer gives the value of the deck,
// the nominal one, which is the `.op` value (golden `sweep_op`).
std::vector<std::string> swept_caveats(const Database& db, Sym name);

// The caveats of the `.temp` lines of `.alter` blocks: they set the
// temperature of the later runs.
std::vector<std::string> temp_alter_caveats(const Database& db);

} // namespace spice::query
