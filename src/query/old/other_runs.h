// The caveats of what the runs after the first change (`.alter` blocks) and of
// swept names. The answers describe the first run.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "query/old/model.h"
#include "query/old/netkey.h"
#include "query/old/paths/walk.h"

namespace spice::query::old {

// The caveat of each `.alter` block that defines `def` again
std::vector<std::string> def_alter_caveats(const Database& db, DefId def);

// The caveat of each `.alter` line that changes the element `name` of `holder`
std::vector<std::string> elem_alter_caveats(const Database& db, DefId holder, Sym name);

// For the definitions, X lines and end element of the path
std::vector<std::string> path_alter_caveats(const Database& db, const Walk& walked);

// `.alter` blocks that set `.option parhier`, then `path_alter_caveats`
std::vector<std::string> param_alter_caveats(const Database& db, const Walk& walked);

// The `.connect` statements of `.alter` blocks that name a node of the net
// `key` (asked as `asked`, before `.connect`): they are not applied.
std::vector<std::string> connect_alter_caveats(const Database& db, const DefNets& nets,
                                               std::uint32_t key, std::uint32_t asked);

// Analyses of the first run that sweep `name`: the answer gives the deck's
// nominal value, which is the `.op` value (golden `sweep_op`).
std::vector<std::string> swept_caveats(const Database& db, Sym name);

std::vector<std::string> temp_alter_caveats(const Database& db);

std::vector<std::string> option_alter_caveats(const Database& db, std::string_view name);

} // namespace spice::query::old
