#include "query/hier/tables.h"

#include <algorithm>

namespace spice::query {

DefTable::DefTable(const Database& db)
    : active(db.defs.size()), devices(db.defs.size()), called(db.names.size()) {
    // (a definition comes after the one that it is written inside)
    for (std::size_t i = 0; i < db.defs.size(); ++i) {
        const Def& d = db.defs[i];
        active[i] = d.alter == 0 && d.dup_of == kNoDef &&
                    (d.parent == kNoDef || active[d.parent.index]);
    }
    for (std::size_t i = 0; i < db.defs.size(); ++i) {
        const Def& d = db.defs[i];
        const std::size_t lines = d.alter == 0 ? d.elements.size() : 0;
        for (std::size_t j = 0; j < lines; ++j) {
            const Element& e = d.elements[j];
            if (e.alter != 0) continue;
            if (e.kind != ElemKind::Instance) {
                ++devices[i];
            } else if (active[i]) {
                x_lines.items.push_back(static_cast<std::uint32_t>(j));
                if (e.callee != kNoSym) called[e.callee.index] = true;
            }
        }
        x_lines.end_row();
    }
}

DefsByName::DefsByName(std::vector<NamedDef> defs) : defs_(std::move(defs)) {
    std::stable_sort(defs_.begin(), defs_.end(),
                     [](const NamedDef& a, const NamedDef& b) { return a.name < b.name; });
}

View<NamedDef> DefsByName::of(Sym name) const {
    // two searches by halves: one name can have very many definitions
    auto first = std::lower_bound(defs_.begin(), defs_.end(), name,
                                  [](const NamedDef& d, Sym n) { return d.name < n; });
    auto last = std::upper_bound(first, defs_.end(), name,
                                 [](Sym n, const NamedDef& d) { return n < d.name; });
    return {defs_.data() + (first - defs_.begin()), defs_.data() + (last - defs_.begin())};
}

std::vector<bool> reach_by_name(const Database& db, const DefTable& defs) {
    std::vector<bool> reach(db.defs.size());
    if (db.root.kind == Root::Kind::None) return reach;
    const DefId start = db.root.kind == Root::Kind::Subckt ? db.root.subckt : kRoot;
    for (DefId at = db.def(start).parent; at != kNoDef; at = db.def(at).parent) {
        reach[at.index] = true;
    }

    std::vector<NamedDef> named;
    for (std::uint32_t i = 1; i < db.defs.size(); ++i) {
        if (defs.active[i]) named.push_back({db.defs[i].name, DefId{i}});
    }
    const DefsByName by_name(std::move(named));

    reach[start.index] = true;
    std::vector<std::uint32_t> work{start.index};
    std::vector<bool> done(db.names.size()); // by name: its definitions are reached
    while (!work.empty()) {
        const std::uint32_t d = work.back();
        work.pop_back();
        for (std::uint32_t j : defs.x_lines.row(d)) {
            const Sym callee = db.defs[d].elements[j].callee;
            if (callee == kNoSym || done[callee.index]) continue;
            done[callee.index] = true;
            for (const NamedDef& target : by_name.of(callee)) {
                if (reach[target.def.index]) continue;
                reach[target.def.index] = true;
                work.push_back(target.def.index);
            }
        }
    }
    return reach;
}

std::vector<bool> hot_defs(const Database& db, const Rows& x_lines, const DefsByName& nested_in) {
    std::vector<bool> hot(db.defs.size());
    if (nested_in.all().empty()) return hot;

    // The definitions that call each name, and those that call a name of
    // `nested_in` themselves
    std::vector<NamedDef> calls;
    std::vector<std::uint32_t> work;
    for (std::uint32_t d = 0; d < db.defs.size(); ++d) {
        for (std::uint32_t j : x_lines.row(d)) {
            const Sym callee = db.defs[d].elements[j].callee;
            if (callee == kNoSym) continue;
            calls.push_back({callee, DefId{d}});
            if (!hot[d] && nested_in.has(callee)) {
                hot[d] = true;
                work.push_back(d);
            }
        }
    }
    const DefsByName callers(std::move(calls));

    // Up from them: a definition that calls the name of a hot one is hot
    std::vector<bool> done(db.names.size()); // by name: its callers are hot
    while (!work.empty()) {
        const std::uint32_t d = work.back();
        work.pop_back();
        const Sym name = db.defs[d].name;
        if (d == kRoot.index || done[name.index]) continue;
        done[name.index] = true;
        for (const NamedDef& caller : callers.of(name)) {
            if (hot[caller.def.index]) continue;
            hot[caller.def.index] = true;
            work.push_back(caller.def.index);
        }
    }
    return hot;
}

} // namespace spice::query
