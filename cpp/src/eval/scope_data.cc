#include "eval/scope_data.h"

#include <algorithm>
#include <utility>

#include "text/chars.h"

namespace spice {

Def Def::of(ValueRef value) {
    Def def;
    if (value.is_number) {
        def.number = value.number;
    } else {
        def.kind = Kind::Expr;
        def.expr.assign(value.expr);
    }
    return def;
}

Def Def::of(const EvalResult& value) {
    Def def;
    if (value.ok) {
        def.number = value.value;
    } else {
        def.kind = Kind::Error;
        def.error = std::make_shared<const EvalError>(value.error);
    }
    return def;
}

const Expr* Session::parse(std::string_view text, EvalError& error) {
    auto found = parsed_.find(text);
    if (found != parsed_.end()) return &found->second->tree;
    auto parsed = std::make_unique<Parsed>();
    if (!parse_expr(text, parsed->tree, error)) return nullptr;
    parsed->text.assign(text);
    const Expr* tree = &parsed->tree;
    std::string_view key = parsed->text;
    parsed_.emplace(key, std::move(parsed));
    return tree;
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
        if (reader.parhier == ParHier::Local) break; // the closest to the reader
    }
    return found; // (global: the last one found, the closest to the top)
}

const Function* find_function(const ScopeData& reader, const std::string& name,
                              const ScopeData*& holder) {
    const Function* found = nullptr;
    std::size_t found_above = 0;
    std::size_t above = 0;
    for (const ScopeData* level = &reader; level != nullptr; level = level->parent, ++above) {
        const auto* entry = find_in(level->statements.functions, name);
        if (entry == nullptr) continue;
        found = &entry->second;
        holder = level;
        found_above = above;
        if (reader.parhier == ParHier::Local) break;
    }
    if (found != nullptr) reader.session->note_read(name, found_above);
    return found;
}

std::string lower(std::string_view name) {
    std::string out(name);
    for (char& c : out) c = ascii_lower(c);
    return out;
}

bool function_key(std::string_view key, std::string& name, std::vector<std::string>& args) {
    std::size_t open = key.find('(');
    if (open == std::string_view::npos || key.back() != ')') return false;
    name = lower(trim_end(trim_start(key.substr(0, open))));
    std::string_view rest = key.substr(open + 1, key.size() - open - 2);
    args.clear();
    while (true) {
        std::size_t comma = rest.find(',');
        std::string_view arg = trim_end(trim_start(rest.substr(0, comma)));
        if (!arg.empty()) args.push_back(lower(arg));
        if (comma == std::string_view::npos) break;
        rest.remove_prefix(comma + 1);
    }
    return true;
}

} // namespace spice
