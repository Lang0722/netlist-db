// The parameters of the levels of a netlist: the statements of a level, its
// active `.if` branches, and the top level with `temper` and `parhier`.
#include "spice/levels.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "text/chars.h"
#include "text/command_names.h"

namespace spice {

namespace {

std::string_view name_of(const Item<KeyValue>& param) { return param.text(param->key); }
std::string_view name_of(const Item<ParamFunction>& function) {
    return function.text(function->name);
}

void define(ParamScope& scope, const Item<KeyValue>& param) {
    Origin origin{Origin::Kind::Param, param.file, param->key, param->value.text()};
    scope.define(name_of(param), value_ref(*param.file, param->value), origin);
}

void define(ParamScope& scope, const Item<ParamFunction>& function) {
    std::vector<std::string_view> args;
    for (Span arg : function->args) args.push_back(function.text(arg));
    const Value& body = function->body;
    Origin origin{Origin::Kind::Function, function.file, function->name, body.text()};
    scope.define_function(name_of(function), args, value_ref(*function.file, body), origin);
}

// Of each name that the branch `set` of a block defines, the last of the
// statements `plain` after the block, from `after` on, wins.
template <class T>
void define_later(ParamScope& scope, const std::vector<T>& plain, std::size_t after,
                  const std::vector<T>& set) {
    for (const T& item : set) {
        for (std::size_t k = plain.size(); k-- > after;) {
            if (!equals_ignore_case(name_of(plain[k]), name_of(item))) continue;
            define(scope, plain[k]);
            break;
        }
    }
}

} // namespace

void define_statements(ParamScope& scope, const Level& level) {
    for (const Item<KeyValue>& param : level.params) define(scope, param);
    for (const Item<ParamFunction>& function : level.functions) define(scope, function);
}

void activate(ParamScope& scope, const Level& level, ActiveBranches& active) {
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) {
            bool holds = true;
            EvalError error;
            if (branch.has_condition && !scope.condition(branch.condition, holds, error)) {
                active.errors.push_back(ConditionError{&block, branch.condition, std::move(error)});
                break;
            }
            if (!holds) continue;
            const std::size_t first = active.branches.size();
            active.branches.push_back(&branch.level);
            define_statements(scope, branch.level);
            activate(scope, branch.level, active);
            // (the branch, and those of the blocks in it)
            for (std::size_t k = first; k < active.branches.size(); ++k) {
                const Level& set = *active.branches[k];
                define_later(scope, level.params, block.at.params, set.params);
                define_later(scope, level.functions, block.at.functions, set.functions);
            }
            break;
        }
    }
}

namespace {

constexpr double kDefaultTemper = 25.0;

// The last `.option parhier` wins; none is `global`. `.option parhier`
// alone means `local`, as measured.
ParHier parhier_of(const std::vector<const Item<Option>*>& options) {
    ParHier parhier = ParHier::Global;
    for (const Item<Option>* option : options) {
        if (!equals_ignore_case(option->text((*option)->name), "parhier")) continue;
        const Value& value = (*option)->value;
        bool says_local =
            value.is_expr() && equals_ignore_case(option->text(value.text()), "local");
        bool local = !value.is_set() || says_local;
        parhier = local ? ParHier::Local : ParHier::Global;
    }
    return parhier;
}

// The last `.option tnom` that is a number; null without one
const Item<Option>* tnom_of(const std::vector<const Item<Option>*>& options) {
    const Item<Option>* tnom = nullptr;
    for (const Item<Option>* option : options) {
        const bool is_tnom = equals_ignore_case(option->text((*option)->name), "tnom");
        if (is_tnom && (*option)->value.is_number()) tnom = option;
    }
    return tnom;
}

// `temper`: the first value of the first `.temp` line, else `tnom`. Else, or
// when the `.temp` value fails, unchanged.
void set_temper(ParamScope& scope, const Item<Option>* tnom,
                const std::vector<const Item<Command>*>& commands) {
    for (const Item<Command>* command : commands) {
        if (command_of(command->text((*command)->name)) != "temp") continue;
        const std::vector<Value>& values = (*command)->values;
        if (values.empty()) return;
        EvalResult value = scope.eval(value_ref(*command->file, values.front()));
        Origin origin{Origin::Kind::Temp, command->file, (*command)->name, values.front().text()};
        if (value.ok) scope.define("temper", ValueRef::of_number(value.value), origin);
        return;
    }
    if (tnom == nullptr) return;
    const Value& value = (*tnom)->value;
    const Origin origin{Origin::Kind::Tnom, tnom->file, (*tnom)->name, value.text()};
    scope.define("temper", ValueRef::of_number(value.as_number()), origin);
}

} // namespace

TopLevel top_level(const Netlist& netlist) {
    const Level& level = netlist.top;
    TopLevel top{ParamScope(ParHier::Global), {}, kDefaultTemper};
    ParamScope& scope = top.scope;
    scope.define("temper", ValueRef::of_number(kDefaultTemper), Origin{Origin::Kind::Engine});
    define_statements(scope, level);
    // Nothing is above the top level, so `parhier` does not matter yet.
    activate(scope, level, top.active);

    const std::vector<const Level*>& active = top.active.branches;
    auto options = in_order(level, active, &Level::options, &BlockPlace::options);
    auto commands = in_order(level, active, &Level::commands, &BlockPlace::commands);
    scope.set_parhier(parhier_of(options));
    const Item<Option>* tnom = tnom_of(options);
    if (tnom != nullptr) top.tnom = (*tnom)->value.as_number();
    set_temper(scope, tnom, commands);
    return top;
}

} // namespace spice
