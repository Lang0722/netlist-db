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
                const std::vector<const Item<Analysis>*>& analyses) {
    for (const Item<Analysis>* line : analyses) {
        if ((*line)->kind != Analysis::Kind::Temp) continue;
        const Value& first = (*line)->values.front();
        const EvalResult value = scope.eval(value_ref(*line->file, first));
        const Origin origin{Origin::Kind::Temp, line->file, (*line)->name, first.text()};
        if (value.ok) scope.define("temper", ValueRef::of_number(value.value), origin);
        return;
    }
    if (tnom == nullptr) return;
    const Value& value = (*tnom)->value;
    const Origin origin{Origin::Kind::Tnom, tnom->file, (*tnom)->name, value.text()};
    scope.define("temper", ValueRef::of_number(value.as_number()), origin);
}

// Whether `name` is a V or I line of the top level, or in an instance (`x1.v1`)
bool names_source(std::string_view name, const Level& level,
                  const std::vector<const Level*>& active) {
    if (name.find('.') != std::string_view::npos) return true;
    for (const ElementLine* line : in_order(level, active, &Level::elements,
                                            &BlockPlace::elements)) {
        const RecordKind kind = line->kind();
        const bool is_source =
            kind == RecordKind::VoltageSource || kind == RecordKind::CurrentSource;
        if (is_source && equals_ignore_case(line->name(), name)) return true;
    }
    return false;
}

// Where a sweep of one name starts, as its line writes it: `dec 2 100 1` at 100
// (`point_first_dec_down`). Null for one that has no name.
const Value* start_of(const Sweep& sweep) {
    if (!sweep.name.is_set()) return nullptr;
    switch (sweep.kind) {
    case Sweep::Kind::Step:
    case Sweep::Kind::Points: return &sweep.values.front();
    case Sweep::Kind::Lin:
    case Sweep::Kind::Dec:
    case Sweep::Kind::Oct: return &sweep.values[1]; // (after the count)
    case Sweep::Kind::Data:
    case Sweep::Kind::Monte:
    case Sweep::Kind::Runs:
    case Sweep::Kind::Optimize: break;
    }
    return nullptr;
}

// HSPICE takes a name that a sweep or a `.data` block has, and no `.param`, for
// a parameter with the first value that they give it. Of several the last one
// counts, but a sweep before a block, also a block that no line uses (decks
// `point_first_*` of scripts/hspice_kit/analyses).
void define_swept(ParamScope& scope, const Level& level,
                  const std::vector<const Level*>& active) {
    auto define = [&](const SourceFile& file, Span name, ValueRef value, Span text) {
        const std::string_view key = text_of(file.text, name);
        Origin function;
        if (scope.defines(key) || scope.origin_of(key, true, function)) return;
        scope.sweep(key, value, Origin{Origin::Kind::Sweep, &file, name, text});
    };
    for (const Item<Data>* block : in_order(level, active, &Level::data, &BlockPlace::data)) {
        const Data& data = **block;
        for (std::size_t k = 0; k < data.params.size(); ++k) {
            if (k < data.numbers.size()) {
                define(*block->file, data.params[k], ValueRef::of_number(data.numbers[k]),
                       Span::none());
            } else if (k < data.expressions.size()) {
                const Value& first = data.expressions[k];
                define(*block->file, data.params[k], value_ref(*block->file, first), first.text());
            }
        }
    }
    for (const auto* line : in_order(level, active, &Level::analyses, &BlockPlace::analyses)) {
        for (const Sweep& sweep : (*line)->sweeps) {
            const Value* start = start_of(sweep);
            if (start == nullptr) continue;
            const std::string_view name = line->text(sweep.name);
            if (equals_ignore_case(name, "temp") || names_source(name, level, active)) continue;
            define(*line->file, sweep.name, value_ref(*line->file, *start), start->text());
        }
    }
}

} // namespace

TopLevel top_level(const Netlist& netlist, const SweepPoint& point) {
    const Level& level = netlist.top;
    TopLevel top{ParamScope(ParHier::Global), {}, kDefaultTemper};
    ParamScope& scope = top.scope;
    scope.define("temper", ValueRef::of_number(kDefaultTemper), Origin{Origin::Kind::Engine});
    define_statements(scope, level);
    // Nothing is above the top level, so `parhier` does not matter yet.
    activate(scope, level, top.active);

    const std::vector<const Level*>& active = top.active.branches;
    auto options = in_order(level, active, &Level::options, &BlockPlace::options);
    scope.set_parhier(parhier_of(options));
    const Item<Option>* tnom = tnom_of(options);
    if (tnom != nullptr) top.tnom = (*tnom)->value.as_number();
    define_swept(scope, level, active);
    set_temper(scope, tnom, in_order(level, active, &Level::analyses, &BlockPlace::analyses));

    const Origin sweep{Origin::Kind::Sweep};
    for (const SweepPoint::Parameter& p : point.parameters) {
        scope.sweep(p.name, ValueRef::of_number(p.value), sweep);
    }
    if (point.temperature) {
        scope.sweep("temper", ValueRef::of_number(*point.temperature), sweep);
    }
    return top;
}

} // namespace spice
