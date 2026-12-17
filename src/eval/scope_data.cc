#include "eval/scope_data.h"

#include <algorithm>
#include <utility>

#include "text/chars.h"

namespace spice {

EvalResult fault_failure(ValueRef value) {
    EvalError error;
    error.kind = EvalError::Kind::Fault;
    error.name.assign(value.expr);
    error.fault = value.fault;
    return EvalResult::failed(std::move(error));
}

Def Def::of(ValueRef value, const Origin& origin) {
    if (!value.is_number && value.fault != Value::Fault::None) {
        return Def::of(fault_failure(value), origin);
    }
    Def def;
    def.origin = origin;
    if (value.is_number) {
        def.number = value.number;
    } else {
        def.kind = Kind::Expr;
        def.expr.assign(value.expr);
    }
    return def;
}

Def Def::of(const EvalResult& value, const Origin& origin) {
    Def def;
    def.origin = origin;
    if (value.ok) {
        def.number = value.value;
    } else {
        def.kind = Kind::Error;
        def.error = std::make_shared<const EvalError>(value.error);
    }
    return def;
}

namespace {

bool calls_statistical(const Expr& expr) {
    if (expr.kind == Expr::Kind::Call && is_statistical(expr.name)) return true;
    for (const Expr& part : expr.parts) {
        if (calls_statistical(part)) return true;
    }
    return false;
}

} // namespace

const Parsed* Session::parse(std::string_view text, EvalError& error) {
    auto found = parsed_.find(text);
    if (found != parsed_.end()) return found->second.get();
    auto parsed = std::make_unique<Parsed>();
    if (!parse_expr(text, parsed->tree, error)) return nullptr;
    parsed->text.assign(text);
    parsed->calls_statistical = calls_statistical(parsed->tree);
    const Parsed* kept = parsed.get();
    std::string_view key = parsed->text;
    parsed_.emplace(key, std::move(parsed));
    return kept;
}

void Session::note_read(const std::string& name, std::size_t levels) {
    if (levels <= kHspiceReadReach) return;
    for (FarRead& far : far_reads_) {
        if (far.name == name) {
            far.levels = std::max(far.levels, levels);
            return;
        }
    }
    far_reads_.push_back(FarRead{name, levels});
}

Binding find_param(const ScopeData& reader, const std::string& key) {
    Binding found;
    std::size_t above = 0;
    for (const ScopeData* level = &reader; level != nullptr; level = level->parent, ++above) {
        if (!level->binds(key)) continue;
        found = Binding{level, above};
        if (reader.parhier == ParHier::Local) break; // closest to the reader
    }
    return found; // global: closest to the top
}

const Function* find_function(const ScopeData& reader, const std::string& name,
                              const ScopeData*& holder, std::size_t& levels_above) {
    const Function* found = nullptr;
    std::size_t above = 0;
    for (const ScopeData* level = &reader; level != nullptr; level = level->parent, ++above) {
        const auto* entry = find_in(level->statements.functions, name);
        if (entry == nullptr) continue;
        found = &entry->second;
        holder = level;
        levels_above = above;
        if (reader.parhier == ParHier::Local) break;
    }
    return found;
}

bool function_key(std::string_view key, std::string& name, std::vector<std::string>& args) {
    std::size_t open = key.find('(');
    if (open == std::string_view::npos || key.back() != ')') return false;
    name = ascii_lower(trim_end(trim_start(key.substr(0, open))));
    std::string_view rest = key.substr(open + 1, key.size() - open - 2);
    args.clear();
    while (true) {
        std::size_t comma = rest.find(',');
        std::string_view arg = trim_end(trim_start(rest.substr(0, comma)));
        if (!arg.empty()) args.push_back(ascii_lower(arg));
        if (comma == std::string_view::npos) break;
        rest.remove_prefix(comma + 1);
    }
    return true;
}

} // namespace spice
