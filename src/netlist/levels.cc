// The parameters of the levels of a netlist: the statements of a level, its
// active `.if` branches, and the top level with `temper` and `parhier`.
#include "spice/levels.h"

#include <string>
#include <utility>

#include "command_names.h"
#include "text/chars.h"

namespace spice {

ValueRef value_ref(const SourceFile& file, const Value& value) {
    if (value.is_expr()) return ValueRef::of_expr(text_of(file.text, value.text()), value.fault());
    return ValueRef::of_number(value.is_number() ? value.as_number() : 0.0);
}

void define_statements(ParamScope& scope, const Level& level, std::size_t first_param,
                       std::size_t first_function) {
    for (std::size_t k = first_param; k < level.params.size(); ++k) {
        const Item<KeyValue>& param = level.params[k];
        Origin origin{Origin::Kind::Param, param.file, param->key, param->value.text()};
        scope.define(param.text(param->key), value_ref(*param.file, param->value), origin);
    }
    std::vector<std::string_view> args;
    for (std::size_t k = first_function; k < level.functions.size(); ++k) {
        const Item<ParamFunction>& function = level.functions[k];
        args.clear();
        for (Span arg : function->args) args.push_back(function.text(arg));
        const Value& body = function->body;
        Origin origin{Origin::Kind::Function, function.file, function->name, body.text()};
        scope.define_function(function.text(function->name), args,
                              value_ref(*function.file, body), origin);
    }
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
            const Level& inner = branch.level;
            active.branches.push_back(&inner);
            define_statements(scope, inner);
            activate(scope, inner, active);
            bool sets = !inner.params.empty() || !inner.functions.empty() || !inner.blocks.empty();
            if (sets) {
                // The plain statements after the block win.
                define_statements(scope, level, block.at.params, block.at.functions);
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

// `temper`: the first value of the first `.temp` line, else the last
// numeric `.option tnom`. Else, or when the `.temp` value fails, unchanged.
void set_temper(ParamScope& scope, const std::vector<const Item<Option>*>& options,
                const std::vector<const Item<Command>*>& commands) {
    for (const Item<Command>* command : commands) {
        if (command_of(command->text((*command)->name)) != "temp") continue;
        const std::vector<Value>& values = (*command)->values;
        if (values.empty()) return;
        EvalResult value = scope.eval(value_ref(*command->file, values.front()));
        Origin origin{Origin::Kind::Temp, command->file, (*command)->name, values.front().text()};
        if (value.ok) scope.set("temper", value, origin);
        return;
    }
    for (auto option = options.rbegin(); option != options.rend(); ++option) {
        const Option& tnom = ***option;
        if (equals_ignore_case((*option)->text(tnom.name), "tnom") && tnom.value.is_number()) {
            Origin origin{Origin::Kind::Tnom, (*option)->file, tnom.name, tnom.value.text()};
            scope.set("temper", EvalResult::of(tnom.value.as_number()), origin);
            return;
        }
    }
}

} // namespace

TopLevel top_level(const Netlist& netlist) {
    const Level& level = netlist.top;
    TopLevel top{ParamScope(ParHier::Global), {}};
    ParamScope& scope = top.scope;
    scope.set("temper", EvalResult::of(kDefaultTemper), Origin{Origin::Kind::Engine});
    define_statements(scope, level);
    // Nothing is above the top level, so `parhier` does not matter yet.
    activate(scope, level, top.active);

    const std::vector<const Level*>& active = top.active.branches;
    auto options = in_order(level, active, &Level::options, &BlockPlace::options);
    auto commands = in_order(level, active, &Level::commands, &BlockPlace::commands);
    scope.set_parhier(parhier_of(options));
    set_temper(scope, options, commands);
    return top;
}

} // namespace spice
