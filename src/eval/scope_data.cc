#include "eval/scope_data.h"

#include <algorithm>
#include <utility>

#include "text/chars.h"

namespace spice {

Def Def::of(ValueRef value, const Origin& origin) {
    Def def;
    def.is_number = value.is_number;
    def.fault = value.fault;
    def.quoted = value.quoted;
    def.number = value.number;
    def.expr.assign(value.expr);
    def.origin = origin;
    return def;
}

EvalError fault_error(std::string_view expr, Value::Fault fault) {
    EvalError error;
    error.kind = EvalError::Kind::Fault;
    error.name.assign(expr);
    error.fault = fault;
    return error;
}

namespace {

bool calls_statistical(const Expr& expr) {
    if (expr.kind == Expr::Kind::Call && is_statistical(expr.name)) return true;
    for (const Expr& part : expr.parts) {
        if (calls_statistical(part)) return true;
    }
    return false;
}

StatisticalUse statistical_use(std::string_view text, const Expr& tree) {
    if (!calls_statistical(tree)) return StatisticalUse::None;
    const bool in_part = std::any_of(tree.parts.begin(), tree.parts.end(), calls_statistical);
    const bool in_group = starts_with(trim_start(text), '(');
    return in_part || in_group ? StatisticalUse::Inside : StatisticalUse::Whole;
}

} // namespace

const Parsed* Session::parse(std::string_view text, EvalError& error) {
    auto found = parsed_.find(text);
    if (found != parsed_.end()) return found->second.get();
    auto parsed = std::make_unique<Parsed>();
    if (!parse_expr(text, parsed->tree, error)) return nullptr;
    parsed->text.assign(text);
    parsed->statistical = statistical_use(text, parsed->tree);
    const Parsed* kept = parsed.get();
    std::string_view key = parsed->text;
    parsed_.emplace(key, std::move(parsed));
    return kept;
}

void Session::note_read(const std::string& name, std::size_t levels) {
    for (FarRead& far : far_reads_) {
        if (far.name == name) {
            far.levels = std::max(far.levels, levels);
            return;
        }
    }
    far_reads_.push_back(FarRead{name, levels});
}

void Session::note_statistical(const Origin& origin, const std::string& function) {
    if (origin.file == nullptr) return;
    const char* key = text_of(origin.file->text, origin.key).data();
    if (statistical_keys_.insert(key).second) {
        statistical_.push_back(StatisticalCall{origin, function});
    }
}

Binding find_param(const ScopeData& reader, const std::string& key, Mode mode) {
    Binding found;
    for (const ScopeData* level = &reader; level != nullptr; level = level->parent) {
        const Params::value_type* def = level->param(key, mode);
        if (def == nullptr) continue;
        found = Binding{level, def};
        if (reader.parhier == ParHier::Local) break; // closest to the reader
    }
    return found; // global: closest to the top
}

const Function* find_function(const ScopeData& reader, const std::string& name,
                              const ScopeData*& holder) {
    const Function* found = nullptr;
    for (const ScopeData* level = &reader; level != nullptr; level = level->parent) {
        const auto* entry = level->function(name);
        if (entry == nullptr) continue;
        found = &entry->second;
        holder = level;
        if (reader.parhier == ParHier::Local) break;
    }
    return found;
}

} // namespace spice
