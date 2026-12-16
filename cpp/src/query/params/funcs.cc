#include "query/params/funcs.h"

#include <algorithm>

#include "query/expr/builtins.h"
#include "query/params/reasons.h"
#include "query/show.h"

namespace spice::query {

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

// The last `.param` function of the first run named `name` of the
// definition of the level `level`
const FuncDef* FuncLookup::func_at(std::size_t level, Sym name) {
    return index_.func_of(scopes_[level].def, name);
}

// The nearest `.param` function `name` of the levels 0 to `level`, in the
// order of `.option parhier`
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

// The instances that evaluate a text of the kind `text` at the level
// `level`, for a caveat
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
// in the body of a function: the nearest one, or under LOCAL the
// top-level one by the creation-order rule. `near` is the nearest `.param`
// function, `top` the top-level one.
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

// `find` for the name of a built-in function with no top-level `.param`
// function, in a text other than the body of a function, where `near` is
// the `.param` function that the instance of `level` finds.
//
// The rule is decided from what the instance of the level finds and what
// the instances that HSPICE creates first found: `any` is the first
// instance created before it that evaluates the text, `none` the first of
// those that finds no `.param` function. The instance that HSPICE creates
// first used the built-in when they are the same.
Lookup FuncLookup::builtin_name(std::size_t level, Sym name, Text text, Near near) {
    const std::string_view shown = db_.name(name);
    const std::uint32_t set = index_.definers(name);
    // no `.param` function of the name anywhere
    if (set == 0) return Lookup::builtin();
    // every instance of the definition of the level finds it
    if (near.func != nullptr && near.level == level) return Lookup::user(near.level, near.func);
    const string instances = what(level, text);
    Lookup near_found =
        near.func != nullptr ? Lookup::user(near.level, near.func) : Lookup::builtin();

    const Sticky any = sticky(level, 0, text, When::Before);
    if (any.kind == Sticky::Kind::No && near.func == nullptr) return Lookup::builtin();
    if (any.kind == Sticky::Kind::Unknown) {
        const reasons::FuncKind kind =
            near.func != nullptr ? reasons::FuncKind::Param : reasons::FuncKind::Builtin;
        near_found.note = note(reasons::shadow_unchecked(shown, instances, kind, any.why));
        return near_found;
    }
    const Sticky none = sticky(level, set, text, When::Before);
    if (none.kind == Sticky::Kind::Unknown) {
        near_found.note = note(reasons::shadow_order_unchecked(shown, instances, none.why));
        return near_found;
    }
    const bool first_used_builtin =
        any.first != nullptr && none.first != nullptr && any.first->lines == none.first->lines;

    if (near.func != nullptr && none.first == nullptr) {
        // The instances up to this one use a `.param` function. A later
        // instance that finds none makes HSPICE reject the deck (golden
        // `func_shadow_more`: x8.xk.rk2 after x7.xk.rk2).
        const Sticky later = sticky(level, set, text, When::After);
        if (later.kind == Sticky::Kind::Instance) {
            near_found.note =
                note(reasons::shadow_later_rejects(shown, instances, later.first->path));
        } else if (later.kind == Sticky::Kind::Unknown) {
            near_found.note = note(reasons::shadow_later_unchecked(shown, instances, later.why));
        }
        return near_found;
    }
    if (near.func != nullptr && first_used_builtin) {
        Lookup builtin = Lookup::builtin();
        builtin.note = note(reasons::shadow_first_builtin(shown, scopes_[near.level].path,
                                                          instances, any.first->path));
        return builtin;
    }
    if (near.func != nullptr) {
        // HSPICE rejects the deck: the first instance used a `.param`
        // function, and `none`, created after it and before this one,
        // found none
        return Lookup::nothing(
            note(reasons::shadow_rejects(shown, instances, any.first->path, none.first->path)));
    }
    if (first_used_builtin) return Lookup::builtin();
    // HSPICE rejects the deck: this instance finds no `.param` function,
    // and the first one used one
    return Lookup::nothing(note(reasons::shadow_none_here(shown, instances, any.first->path)));
}

// With `When::Before`: whether an instance that HSPICE creates before the
// instance of the level `level` evaluates the same text (of the kind
// `text`) and finds no definition of the function on its instance path
// (none of the definitions of the set `set`, see `ListIndex::definers`;
// any instance for the empty set 0), so that it uses the top-level one (or
// the built-in), with that instance. With `When::After`, the same for all
// the instances that evaluate the text, in creation order.
//
// The instances that evaluate the text: for a text of the body each
// instance of the definition of the level, for a default each one whose X
// line does not override the name, for an override each instance that the
// X line of the level makes (golden `func_sticky_ovr_local`: a `.subckt`
// default that the X line of the first instance overrides does not count,
// and two X lines with the same override text count separately; golden
// `sticky_lazy_local`: x1.xl.rp, a body `.param` that the X line of the
// first instance overrides does not count either, and x9.xl.ru, a body
// `.param` that no element of the earlier instance uses still counts).
// Any such earlier instance counts, not only the first one (golden
// `func_sticky_ovr_local`: cf6, then w6, then cf6); the walk gives the
// first one. Memoized for the call.
FuncLookup::Sticky FuncLookup::sticky(std::size_t level, std::uint32_t set, Text text,
                                      When when) {
    const StickyKey key{static_cast<std::uint32_t>(level), text.unit(), set, when};
    budget_.step(1);
    if (auto known = sticky_.find(key); known != sticky_.end()) return known->second;
    Sticky found;
    if (when == When::Before && text.is(Text::Kind::Default)) {
        // the instances that evaluate a default are some of those of the
        // body, in the same order: the first of those is the first of
        // these when its X line does not override the name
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
    // a scope above every instance (the definition that the load named as
    // the top) that defines the function hides the top-level one from all
    // of them
    for (std::size_t j = 1; j <= level; ++j) {
        if (!scopes_[j].x.is_set() && defines(scopes_[j].def)) return {};
    }
    if (db_.root.kind == Root::Kind::None) return {};
    if (db_.hier.too_large || db_.hier.nodes.empty()) {
        return {Sticky::Kind::Unknown, nullptr, reasons::kNotAnalysed};
    }
    Until until;
    until.has_before = when == When::Before;
    if (until.has_before) {
        // the X-line indices of the instance of `level` from the root
        for (std::size_t j = 1; j <= level; ++j) {
            if (scopes_[j].x.is_set()) until.before.push_back(scopes_[j].x.elem);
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
    WalkOutcome outcome = first_instance(db_, until, definers, evaluates, budget_, reached_);
    switch (outcome.kind) {
    case WalkOutcome::Kind::None: break;
    case WalkOutcome::Kind::First:
        return {Sticky::Kind::Instance, std::make_shared<const First>(std::move(outcome.first)),
                ""};
    case WalkOutcome::Kind::TooLarge: return {Sticky::Kind::Unknown, nullptr, reasons::kTooLarge};
    }
    return {};
}

} // namespace spice::query
