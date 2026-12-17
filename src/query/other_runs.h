// What the runs after the first one (`.alter` blocks) and the sweeps of the
// analyses change: the answers describe the first run, at its `.op` point,
// and say so with these caveats (golden `alter`: the changes of the `.alter`
// blocks accumulate over the runs).
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "query/session.h"

namespace spice::query {


// The definitions of the name of `def` (one of the top level) in the later runs
std::vector<std::string> subckt_alter_caveats(const Session& session, const SubcktDef& def);
// The element lines `name` of the top level in the later runs
std::vector<std::string> line_alter_caveats(const Session& session, std::string_view name);
// The `.param name` of the later runs
std::vector<std::string> param_alter_caveats(const Session& session, std::string_view name);
// The `.param name(...)` of the later runs
std::vector<std::string> function_alter_caveats(const Session& session, std::string_view name);
// The `.connect` lines of the later runs that name a node for which
// `joins(node)` holds
std::vector<std::string> connect_alter_caveats(const Session& session,
                                               const std::function<bool(std::string_view)>& joins);
// The `.model` cards of the name in the `.alter` blocks: ". `.alter #k` at
// file:line defines the model again (this is the first run)" for each.
std::string model_alter_note(const Session& session, std::string_view name);
// The `.model name` cards of the later runs
std::vector<std::string> model_alter_caveats(const Session& session, std::string_view name);
// The `.option name` of the later runs
std::vector<std::string> option_alter_caveats(const Session& session, std::string_view name);
// The `.option parhier` of the later runs: a later run can take other definitions
std::vector<std::string> parhier_alter_caveats(const Session& session);
// The `.temp` lines of the later runs
std::vector<std::string> temp_alter_caveats(const Session& session);

// The analyses of the first run that sweep `name` (a parameter, a source, or
// `temp`): `.dc`, the `sweep` of `.tran`, `.ac` and `.noise`, and the
// parameters of the `.data` block of a `data=`. Not `.step`, which HSPICE
// ignores (golden `step_param`).
std::vector<std::string> swept_caveats(const Session& session, std::string_view name);

} // namespace spice::query
