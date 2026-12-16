// What the runs after the first change: the `.alter` blocks that change a
// definition, an element, the temperature or the nodes that `.connect`
// joins, and the analyses that sweep a name. The answers describe the
// first run; a caveat names each block that changes what an answer shows.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "query/model.h"
#include "query/netkey.h"
#include "query/paths/walk.h"

namespace spice::query {

// The caveat of each `.alter` block that defines `def` again
std::vector<std::string> def_alter_caveats(const Database& db, DefId def);

// The caveat of each `.alter` line that changes the element named `name`
// of `holder`
std::vector<std::string> elem_alter_caveats(const Database& db, DefId holder, Sym name);

// The caveats of `.alter` blocks that define again a definition of the
// path `walked`, or that change an X line of the path or the element at
// its end
std::vector<std::string> path_alter_caveats(const Database& db, const Walk& walked);

// For the values of parameters on the path `walked`: the caveats of the
// `.alter` blocks that set `.option parhier`, then `path_alter_caveats`
std::vector<std::string> param_alter_caveats(const Database& db, const Walk& walked);

// The caveats of the `.connect` statements of `.alter` blocks of the
// definition of `nets` that name a node of the net `key` (asked with the
// key `asked`, before `.connect`): they are not applied (connect.h).
std::vector<std::string> connect_alter_caveats(const Database& db, const DefNets& nets,
                                               std::uint32_t key, std::uint32_t asked);

// The caveats of the analyses of the first run that sweep the name `name`
// (a parameter, a source, `temp`): the answer gives the value of the deck,
// the nominal one, which is the `.op` value (golden `sweep_op`).
std::vector<std::string> swept_caveats(const Database& db, Sym name);

// The caveats of the `.temp` lines of `.alter` blocks: they set the
// temperature of the later runs.
std::vector<std::string> temp_alter_caveats(const Database& db);

// The caveats of the `.option name` items of `.alter` blocks
std::vector<std::string> option_alter_caveats(const Database& db, std::string_view name);

} // namespace spice::query
