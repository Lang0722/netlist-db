#include "spice/levels.h"

#include <string>
#include <utility>

#include "command_names.h"
#include "text/chars.h"

namespace spice {

ValueRef value_ref(const SourceFile& file, const Value& value) {
    if (value.is_expr()) return ValueRef::of_expr(text_of(file.text, value.as_expr()));
    return ValueRef::of_number(value.is_number() ? value.as_number() : 0.0);
}

void define_statements(ParamScope& scope, const Level& level, std::size_t first_param,
                       std::size_t first_function) {
    for (std::size_t k = first_param; k < level.params.size(); ++k) {
        const Item<KeyValue>& param = level.params[k];
        scope.define(param.text(param->key), value_ref(*param.file, param->value));
    }
    std::vector<std::string_view> args;
    for (std::size_t k = first_function; k < level.functions.size(); ++k) {
        const Item<ParamFunction>& function = level.functions[k];
        args.clear();
        for (Span arg : function->args) args.push_back(function.text(arg));
        scope.define_function(function.text(function->name), args, function.text(function->body));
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
                // (the plain statements after the block win)
                define_statements(scope, level, block.at.params, block.at.functions);
            }
            break;
        }
    }
}

namespace {

// Whether `command`, the name of a dot command as written, is `.temp`.
bool is_temp(std::string_view command) {
    std::string name(command);
    for (char& c : name) c = ascii_lower(c);
    return canonical_command(std::string_view(name)) == "temp";
}

} // namespace

TopLevel top_level(const Netlist& netlist) {
    const Level& level = netlist.top;
    TopLevel top{ParamScope(ParHier::Global), {}};
    ParamScope& scope = top.scope;
    scope.set("temper", EvalResult::of(25.0));
    define_statements(scope, level);
    // (the top level has nothing above it: its conditions do not depend on
    // `parhier`)
    activate(scope, level, top.active);

    // The last `.option parhier` and the last `.option tnom` with a number
    auto options = in_order(level, top.active.branches, &Level::options, &BlockPlace::options);
    const Item<Option>* parhier = nullptr;
    const Item<Option>* tnom = nullptr;
    for (const Item<Option>* option : options) {
        std::string_view name = option->text((*option)->name);
        if (equals_ignore_case(name, "parhier")) parhier = option;
        if (equals_ignore_case(name, "tnom") && (*option)->value.is_number()) tnom = option;
    }
    // (`.option parhier` alone means `local`, as measured)
    bool local = false;
    if (parhier != nullptr) {
        const Value& value = (*parhier)->value;
        local = !value.is_set() ||
                (value.is_expr() && equals_ignore_case(parhier->text(value.as_expr()), "local"));
    }
    scope.set_parhier(local ? ParHier::Local : ParHier::Global);

    auto commands = in_order(level, top.active.branches, &Level::commands, &BlockPlace::commands);
    const Item<Command>* temp = nullptr;
    for (const Item<Command>* command : commands) {
        if (is_temp(command->text((*command)->name))) {
            temp = command;
            break;
        }
    }
    if (temp != nullptr) {
        EvalResult value = scope.eval_text(first_temp(temp->text((*temp)->raw)));
        if (value.ok) scope.set("temper", value);
    } else if (tnom != nullptr) {
        scope.set("temper", EvalResult::of((*tnom)->value.as_number()));
    }
    return top;
}

} // namespace spice
