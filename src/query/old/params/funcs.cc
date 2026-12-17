#include "query/old/params/funcs.h"

#include <algorithm>
#include <optional>

#include "query/old/expr/builtins.h"
#include "query/old/params/reasons.h"
#include "query/old/show.h"

namespace spice::query::old {

namespace {

using std::string;

std::uint64_t mixed(std::uint64_t hash, std::uint64_t value) {
    return (hash ^ value) * 0x9E3779B97F4A7C15ull;
}

std::uint64_t text_bits(Text text) {
    return (static_cast<std::uint64_t>(text.kind) << 32) | text.name.index;
}

} // namespace

bool FuncLookup::FoundKey::operator==(const FoundKey& other) const {
    return level == other.level && name == other.name && text == other.text;
}

bool FuncLookup::StickyKey::operator==(const StickyKey& other) const {
    return level == other.level && unit == other.unit && set == other.set && when == other.when;
}

std::size_t FuncLookup::KeyHash::operator()(const FoundKey& key) const {
    std::uint64_t hash = mixed(key.level, key.name.index);
    return static_cast<std::size_t>(mixed(hash, text_bits(key.text)));
}

std::size_t FuncLookup::KeyHash::operator()(const StickyKey& key) const {
    std::uint64_t hash = mixed(key.level, text_bits(key.unit));
    hash = mixed(hash, key.set);
    return static_cast<std::size_t>(mixed(hash, static_cast<std::uint64_t>(key.when)));
}

const FuncDef* FuncLookup::func_at(std::size_t level, Sym name) {
    return index_.func_of(scopes_[level].def, name);
}

// In the order of `.option parhier`
FuncLookup::Near FuncLookup::nearest(std::size_t level, Sym name) {
    if (db_.parhier == Parhier::Global) {
        for (std::size_t j = 0; j <= level; ++j) {
            if (const FuncDef* func = func_at(j, name)) return {j, func};
        }
    } else {
        for (std::size_t j = level + 1; j-- > 0;) {
            if (const FuncDef* func = func_at(j, name)) return {j, func};
        }
    }
    return {};
}

// The instances that evaluate the text, for a caveat
string FuncLookup::what(std::size_t level, Text text) const {
    const Scope& scope = scopes_[level];
    if (text.is(Text::Kind::Override) && scope.x.is_set()) {
        const Sym line = db_.def(scope.x.holder).elements[scope.x.elem].name;
        return "made by the same `X` line (`" + string(db_.name(line)) + "` in `" +
               def_name(db_, scope.x.holder) + "`)";
    }
    const string def = def_name(db_, scope.def);
    if (text.is(Text::Kind::Default)) {
        return "of `" + def + "` whose `X` line does not override `" +
               string(db_.name(text.name)) + "`";
    }
    return "of `" + def + "`";
}

std::uint32_t FuncLookup::note(string text) {
    notes_.push_back(std::move(text));
    return static_cast<std::uint32_t>(notes_.size() - 1);
}

bool FuncLookup::overrides(ElemAt line, Sym name) {
    return index_.override_of(line.holder, line.elem, name).param != nullptr;
}

bool FuncLookup::is_user(std::size_t level, std::string_view name, Text text) {
    Sym sym;
    return db_.names.find(name, sym) && find(level, sym, text).is_user();
}

const Expr* FuncLookup::unknown_call(const Expr& expr, std::size_t level, Text text) {
    if (expr.kind == Expr::Kind::Call && !is_builtin(expr.name) &&
        !is_user(level, expr.name, text)) {
        return &expr;
    }
    for (const Expr& part : expr.parts) {
        if (const Expr* call = unknown_call(part, level, text)) return call;
    }
    return nullptr;
}

Lookup FuncLookup::find(std::size_t level, Sym name, Text text) {
    budget_.step(1);
    const FoundKey key{static_cast<std::uint32_t>(level), name, text};
    if (auto known = found_.find(key); known != found_.end()) return known->second;
    const Near near = nearest(level, name);
    const FuncDef* top = func_at(0, name);
    const bool declared =
        text.is(Text::Kind::Func) || !is_builtin(db_.name(name)) || top != nullptr;
    const Lookup found = declared ? declared_name(level, name, text, near, top)
                                  : builtin_name(level, name, text, near);
    found_.emplace(key, found);
    return found;
}

// `find` for a name with a top-level `.param` function or no built-in, or
// in a function body: the nearest, or under LOCAL the top-level one by the
// creation-order rule.
Lookup FuncLookup::declared_name(std::size_t level, Sym name, Text text, Near near,
                                 const FuncDef* top) {
    const std::string_view shown = db_.name(name);
    if (near.func == nullptr) {
        if (is_builtin(shown)) return Lookup::builtin();
        return Lookup::nothing(note(reasons::not_visible(shown)));
    }
    Lookup nearest = Lookup::user(near.level, near.func);
    if (text.is(Text::Kind::Func) || db_.parhier == Parhier::Global || near.level == 0 ||
        near.level == level || top == nullptr) {
        return nearest;
    }
    const string& near_path = scopes_[near.level].path;
    const string instances = what(level, text);
    const Sticky earlier = sticky(level, index_.definers(name), text, When::Before);
    switch (earlier.kind) {
    case Sticky::Kind::No: break;
    case Sticky::Kind::Instance: {
        Lookup kept = Lookup::user(0, top);
        kept.note = note(reasons::sticky_top(shown, near_path, instances, earlier.first->path));
        return kept;
    }
    case Sticky::Kind::Unknown:
        nearest.note = note(reasons::sticky_unchecked(shown, near_path, instances, earlier.why));
        break;
    }
    return nearest;
}

// `find` for a built-in name with no top-level `.param` function, outside a
// function body. The first instance created before this one that evaluates
// the text decides; it used the built-in when it is also the first of them
// that finds no `.param` function.
Lookup FuncLookup::builtin_name(std::size_t level, Sym name, Text text, Near near) {
    const std::uint32_t set = index_.definers(name);
    if (set == 0) return Lookup::builtin();
    const bool finds_param = near.func != nullptr;
    // every instance of the definition of the level finds it
    if (finds_param && near.level == level) return Lookup::user(near.level, near.func);
    Lookup here = finds_param ? Lookup::user(near.level, near.func) : Lookup::builtin();
    const Sticky first_any = sticky(level, 0, text, When::Before);
    if (first_any.kind == Sticky::Kind::No && !finds_param) return here;

    const std::string_view shown = db_.name(name);
    const string instances = what(level, text);
    if (first_any.kind == Sticky::Kind::Unknown) {
        const reasons::FuncKind kind =
            finds_param ? reasons::FuncKind::Param : reasons::FuncKind::Builtin;
        here.note = note(reasons::shadow_unchecked(shown, instances, kind, first_any.why));
        return here;
    }
    const Sticky first_none = sticky(level, set, text, When::Before);
    if (first_none.kind == Sticky::Kind::Unknown) {
        here.note = note(reasons::shadow_order_unchecked(shown, instances, first_none.why));
        return here;
    }
    const bool first_used_builtin = first_any.first != nullptr && first_none.first != nullptr &&
                                    first_any.first->lines == first_none.first->lines;

    if (!finds_param) {
        if (first_used_builtin) return here;
        // rejected: this instance finds no `.param` function, the first one used one
        return Lookup::nothing(
            note(reasons::shadow_none_here(shown, instances, first_any.first->path)));
    }
    if (first_none.first == nullptr) {
        // A later instance that finds none makes HSPICE reject the deck
        // (golden `func_shadow_more`)
        const Sticky later = sticky(level, set, text, When::After);
        if (later.kind == Sticky::Kind::Instance) {
            here.note = note(reasons::shadow_later_rejects(shown, instances, later.first->path));
        } else if (later.kind == Sticky::Kind::Unknown) {
            here.note = note(reasons::shadow_later_unchecked(shown, instances, later.why));
        }
        return here;
    }
    if (first_used_builtin) {
        Lookup builtin = Lookup::builtin();
        builtin.note = note(reasons::shadow_first_builtin(shown, scopes_[near.level].path,
                                                          instances, first_any.first->path));
        return builtin;
    }
    // rejected: the first instance used a `.param` function, and
    // `first_none`, created between it and this one, found none
    return Lookup::nothing(note(reasons::shadow_rejects(shown, instances, first_any.first->path,
                                                        first_none.first->path)));
}

// The first instance, created before the one of `level` (`When::Before`) or
// any (`When::After`), that evaluates the same text and finds none of the
// definitions of the set `set` on its path (any instance for the set 0).
// Who evaluates a text: a body, each instance of the definition; a default,
// each whose X line does not override the name; an override, each instance
// of that X line (golden `func_sticky_ovr_local`, `sticky_lazy_local`).
// Any earlier instance counts, not only the first (golden
// `func_sticky_ovr_local`: cf6, then w6, then cf6).
FuncLookup::Sticky FuncLookup::sticky(std::size_t level, std::uint32_t set, Text text,
                                      When when) {
    const StickyKey key{static_cast<std::uint32_t>(level), text.unit(), set, when};
    budget_.step(1);
    if (auto known = sticky_.find(key); known != sticky_.end()) return known->second;
    Sticky found;
    if (when == When::Before && text.is(Text::Kind::Default)) {
        // those that evaluate a default are a subset of the body's, in order
        found = sticky(level, set, Text::body(), When::Before);
        if (found.kind == Sticky::Kind::Instance && overrides(found.first->line(), text.name)) {
            found = walk(level, set, text, when);
        }
    } else {
        found = walk(level, set, text, when);
    }
    sticky_.emplace(key, found);
    return found;
}

// The walk of `sticky`, not memoized
FuncLookup::Sticky FuncLookup::walk(std::size_t level, std::uint32_t set, Text text, When when) {
    const std::vector<DefId>& definers = index_.definer_set(set);
    auto defines = [&](DefId def) {
        return std::binary_search(definers.begin(), definers.end(), def);
    };
    const DefId target = scopes_[level].def;
    const ElemAt line = scopes_[level].x;
    if (!line.is_set() || defines(target)) return {};
    // a definition named as the top that defines the function hides the
    // top-level one from all instances
    for (std::size_t j = 1; j <= level; ++j) {
        if (!scopes_[j].x.is_set() && defines(scopes_[j].def)) return {};
    }
    if (db_.root.kind == Root::Kind::None) return {};
    if (db_.hier.too_large || db_.hier.nodes.empty()) {
        return {Sticky::Kind::Unknown, nullptr, reasons::kNotAnalysed};
    }
    std::optional<std::vector<std::uint32_t>> before; // the X lines of the level's instance
    if (when == When::Before) {
        before.emplace();
        for (std::size_t j = 1; j <= level; ++j) {
            if (scopes_[j].x.is_set()) before->push_back(scopes_[j].x.elem);
        }
    }
    auto evaluates = [&](ElemAt made_by, DefId def) {
        switch (text.kind) {
        case Text::Kind::Body:
        case Text::Kind::Func: break;
        case Text::Kind::Override: return made_by == line ? Evaluates::Yes : Evaluates::No;
        case Text::Kind::Default: {
            if (def != target) return Evaluates::No;
            const Def& holder = db_.def(made_by.holder);
            const std::size_t overrides_on_line =
                holder.params_of(holder.elements[made_by.elem]).size();
            if (budget_.sticky_over(std::min(overrides_on_line, kBigScope))) {
                return Evaluates::OverBudget;
            }
            return overrides(made_by, text.name) ? Evaluates::No : Evaluates::Yes;
        }
        }
        return def == target ? Evaluates::Yes : Evaluates::No;
    };
    WalkOutcome outcome = first_instance(db_, before, definers, evaluates, budget_, reached_);
    switch (outcome.kind) {
    case WalkOutcome::Kind::None: break;
    case WalkOutcome::Kind::First:
        return {Sticky::Kind::Instance, std::make_shared<const First>(std::move(outcome.first)),
                ""};
    case WalkOutcome::Kind::TooLarge: return {Sticky::Kind::Unknown, nullptr, reasons::kTooLarge};
    }
    return {};
}

} // namespace spice::query::old
