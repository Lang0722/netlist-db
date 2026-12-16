#include "query/params/index.h"

#include <map>

namespace spice::query {

namespace {

// A definition with at least this many `.param` functions gets an index
// of them by name at the first lookup in a call.
constexpr std::size_t kShortFuncs = 16;

// The linear scans of a long list before it gets an index
constexpr std::uint32_t kScans = 16;

template <class T>
View<T> view_of(const std::vector<T>& list) {
    return {list.data(), list.data() + list.size()};
}

} // namespace

std::size_t ListIndex::ListHash::operator()(const List& list) const {
    std::uint64_t key = (static_cast<std::uint64_t>(list.def.index) << 32) | list.elem;
    return static_cast<std::size_t>((key ^ static_cast<std::uint64_t>(list.kind)) *
                                    0x9E3779B97F4A7C15ull);
}

ListIndex::ListIndex(const Database& db, Budget& budget)
    : db_(db), budget_(budget), definer_sets_(1) {}

Listed ListIndex::local_param(DefId def, Sym name) {
    return last_of({List::Kind::Params, def, 0}, view_of(db_.def(def).params), name);
}

Listed ListIndex::default_of(DefId def, Sym name) {
    return last_of({List::Kind::Defaults, def, 0}, view_of(db_.def(def).defaults), name);
}

Listed ListIndex::override_of(DefId holder, std::uint32_t elem, Sym name) {
    const Def& def = db_.def(holder);
    return last_of({List::Kind::Overrides, holder, elem}, def.params_of(def.elements[elem]), name);
}

// The last item of the first run named `name` of `list` (the list `key`),
// with its place: a linear scan, or, for a long list scanned kScans times
// in this call, an index.
Listed ListIndex::last_of(List key, View<ParamDef> list, Sym name) {
    auto found = [&](std::size_t i) {
        return Listed{DefAt{key, static_cast<std::uint32_t>(i)}, &list[i]};
    };
    auto scan = [&] {
        budget_.step(list.size());
        for (std::size_t i = list.size(); i-- > 0;) {
            if (list[i].name == name && list[i].alter == 0) return found(i);
        }
        return Listed{};
    };
    if (list.size() < kBigScope) return scan();
    Scan& entry = scans_[key];
    if (!entry.indexed) {
        if (++entry.scans <= kScans) return scan();
        // later items replace earlier ones: the last one wins
        budget_.step(list.size());
        for (std::size_t i = 0; i < list.size(); ++i) {
            if (list[i].alter == 0) entry.last[list[i].name.index] = static_cast<std::uint32_t>(i);
        }
        entry.indexed = true;
    }
    auto at = entry.last.find(name.index);
    return at == entry.last.end() ? Listed{} : found(at->second);
}

const FuncDef* ListIndex::func_of(DefId def, Sym name) {
    const std::vector<FuncDef>& funcs = db_.def(def).funcs;
    if (funcs.size() < kShortFuncs) {
        budget_.step(funcs.size());
        for (std::size_t i = funcs.size(); i-- > 0;) {
            if (funcs[i].name == name && funcs[i].alter == 0) return &funcs[i];
        }
        return nullptr;
    }
    budget_.step(1);
    const FuncsByName& by_name = funcs_by_name(def);
    auto entry = by_name.find(name.index);
    return entry == by_name.end() ? nullptr : entry->second.last;
}

std::vector<const FuncDef*> ListIndex::func_alters(DefId def, Sym name) {
    std::vector<const FuncDef*> alters;
    if (db_.alters.empty()) return alters;
    const std::vector<FuncDef>& funcs = db_.def(def).funcs;
    if (funcs.size() < kShortFuncs) {
        budget_.step(funcs.size());
        for (const FuncDef& func : funcs) {
            if (func.name == name && func.alter != 0) alters.push_back(&func);
        }
        return alters;
    }
    budget_.step(1);
    const FuncsByName& by_name = funcs_by_name(def);
    auto entry = by_name.find(name.index);
    return entry == by_name.end() ? alters : entry->second.alters;
}

// The `.param` functions of `def` by name, indexed at the first use
const ListIndex::FuncsByName& ListIndex::funcs_by_name(DefId def) {
    auto [entry, is_new] = funcs_.try_emplace(def.index);
    if (is_new) {
        const std::vector<FuncDef>& funcs = db_.def(def).funcs;
        budget_.step(funcs.size());
        for (const FuncDef& func : funcs) {
            FuncEntry& named = entry->second[func.name.index];
            if (func.alter == 0) {
                named.last = &func;
            } else {
                named.alters.push_back(&func);
            }
        }
    }
    return entry->second;
}

std::uint32_t ListIndex::definers(Sym name) {
    budget_.step(1);
    if (!has_definers_) build_definers();
    auto set = definers_.find(name.index);
    return set == definers_.end() ? 0 : set->second;
}

// The sets of all the function names, built at the first use in a call
void ListIndex::build_definers() {
    has_definers_ = true;
    std::map<std::uint32_t, std::vector<DefId>> by_name; // function name -> its definitions
    for (std::uint32_t d = kRoot.index + 1; d < db_.defs.size(); ++d) {
        const std::vector<FuncDef>& funcs = db_.defs[d].funcs;
        budget_.step(funcs.size());
        for (const FuncDef& func : funcs) {
            if (func.alter != 0) continue;
            std::vector<DefId>& defs = by_name[func.name.index];
            if (defs.empty() || defs.back() != DefId{d}) defs.push_back(DefId{d});
        }
    }
    std::map<std::vector<DefId>, std::uint32_t> ids;
    for (auto& [name, defs] : by_name) {
        budget_.step(defs.size());
        auto [id, is_new] = ids.try_emplace(defs, static_cast<std::uint32_t>(definer_sets_.size()));
        if (is_new) definer_sets_.push_back(std::move(defs));
        definers_[name] = id->second;
    }
}

std::vector<AlterParam> ListIndex::alter_params(Sym name) {
    if (db_.alters.empty()) return {};
    if (!has_alter_params_) {
        has_alter_params_ = true;
        for (const ParamDef& param : db_.def(kRoot).params) {
            if (param.alter == 0) continue;
            alter_params_[param.name.index].push_back({param.alter, param.loc});
        }
    }
    auto found = alter_params_.find(name.index);
    return found == alter_params_.end() ? std::vector<AlterParam>{} : found->second;
}

} // namespace spice::query
