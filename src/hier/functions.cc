// The `.param` functions that a level defines.
#include "hier/functions.h"

#include <vector>

#include "eval/scope_data.h"
#include "netlist/level_walk.h"
#include "text/chars.h"

namespace spice {

void add_functions(const Level& level, std::unordered_set<std::string>& names) {
    std::string name;
    std::vector<std::string> args;
    for_each_branch(level, [&](const Level& at) {
        for (const Item<KeyValue>& param : at.params) {
            if (function_key(param.text(param->key), name, args)) names.insert(name);
        }
        for (const Item<ParamFunction>& function : at.functions) {
            names.insert(ascii_lower(function.text(function->name)));
        }
    });
}

void add_functions(const SubcktDef& def, std::unordered_set<std::string>& names) {
    std::string name;
    std::vector<std::string> args;
    for (const KeyValue& kv : def.def->params) {
        if (function_key(text_of(def.file->text, kv.key), name, args)) names.insert(name);
    }
    add_functions(def.body, names);
}

} // namespace spice
