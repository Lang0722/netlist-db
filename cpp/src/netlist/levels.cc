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

// The temperature of a circuit that sets none
constexpr double kDefaultTemper = 25.0;

// Whether `command`, the name of a dot command as written, is `.temp`.
bool is_temp(std::string_view command) {
    std::string name = ascii_lower(command);
    return canonical_command(name) == "temp";
}

// The rule of the last `.option parhier` of `options`; `global` when there
// is none. `.option parhier` alone means `local`, as measured.
ParHier parhier_of(const std::vector<const Item<Option>*>& options) {
    ParHier parhier = ParHier::Global;
    for (const Item<Option>* option : options) {
        if (!equals_ignore_case(option->text((*option)->name), "parhier")) continue;
        const Value& value = (*option)->value;
        bool local = !value.is_set() ||
                     (value.is_expr() && equals_ignore_case(option->text(value.as_expr()), "local"));
        parhier = local ? ParHier::Local : ParHier::Global;
    }
    return parhier;
}

// Sets `temper` at `scope`: the first value of the first `.temp` line of
// `commands`, else the last `.option tnom` of `options` that is a number.
// With neither, or with a `.temp` value that cannot be computed, `temper`
// stays as it is.
void set_temper(ParamScope& scope, const std::vector<const Item<Option>*>& options,
                const std::vector<const Item<Command>*>& commands) {
    for (const Item<Command>* command : commands) {
        if (!is_temp(command->text((*command)->name))) continue;
        EvalResult value = scope.eval_text(first_temp(command->text((*command)->raw)));
        if (value.ok) scope.set("temper", value);
        return;
    }
    for (auto option = options.rbegin(); option != options.rend(); ++option) {
        const Value& value = (**option)->value;
        if (equals_ignore_case((*option)->text((**option)->name), "tnom") && value.is_number()) {
            scope.set("temper", EvalResult::of(value.as_number()));
            return;
        }
    }
}

} // namespace

std::string_view first_temp(std::string_view raw) {
    std::string_view text = trim_start(raw);
    while (starts_with(text, '=')) text.remove_prefix(1);
    text = trim_start(text);
    if (text.empty()) return text;
    char first = text.front();
    if (first == '\'' || first == '"') {
        std::size_t close = text.find(first, 1);
        return close == std::string_view::npos ? text : text.substr(0, close + 1);
    }
    // (a `$` inside a name is a part of the name)
    bool number = is_ascii_digit(first) || first == '.' || first == '+' || first == '-';
    std::size_t len = 0;
    while (len < text.size()) {
        Char c = first_char(text.substr(len));
        if (is_whitespace(c.code) || c.code == ',' || (number && c.code == '$')) break;
        len += c.len;
    }
    return text.substr(0, len);
}

TopLevel top_level(const Netlist& netlist) {
    const Level& level = netlist.top;
    TopLevel top{ParamScope(ParHier::Global), {}};
    ParamScope& scope = top.scope;
    scope.set("temper", EvalResult::of(kDefaultTemper));
    define_statements(scope, level);
    // (the top level has nothing above it: its conditions do not depend on
    // `parhier`)
    activate(scope, level, top.active);

    const std::vector<const Level*>& active = top.active.branches;
    auto options = in_order(level, active, &Level::options, &BlockPlace::options);
    auto commands = in_order(level, active, &Level::commands, &BlockPlace::commands);
    scope.set_parhier(parhier_of(options));
    set_temper(scope, options, commands);
    return top;
}

} // namespace spice
