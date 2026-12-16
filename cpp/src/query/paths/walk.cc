#include "query/paths/walk.h"

#include <algorithm>

#include "query/paths/flat.h"

namespace spice::query {

ElemAt Walk::element() const {
    switch (end) {
    case End::Root: return {};
    case End::Element: return {levels.back().def(), end_elem};
    case End::Instance: return end_instance.x;
    }
    return {};
}

DefId Walk::binding() const { return end == End::Instance ? end_instance.def() : kNoDef; }

std::vector<DefId> Walk::instance_defs() const {
    std::vector<DefId> defs;
    for (const PathLevel& level : levels) defs.push_back(level.def());
    if (end == End::Instance) defs.push_back(end_instance.def());
    return defs;
}

std::vector<Walk::Line> Walk::lines() const {
    std::vector<Line> lines;
    for (std::size_t k = 1; k < levels.size(); ++k) lines.push_back({levels[k].x, levels[k].def()});
    if (end != End::Root) lines.push_back({element(), binding()});
    return lines;
}

bool walk(const Database& db, std::string_view path, Want want, Walk& walked, QueryError& error) {
    if (walk_literal(db, path, want, walked, error)) return true;
    // (the error of the path as written stays when no other reading names an element)
    return !db.flattened.empty() && walk_flattened(db, path, want, walked);
}

bool has_dotted_instances(const Database& db) {
    auto dotted = [&](const Element& e) {
        return e.kind == ElemKind::Instance && db.name(e.name).find('.') != std::string_view::npos;
    };
    return db.dotted_instances.get([&] {
        return std::any_of(db.defs.begin(), db.defs.end(), [&](const Def& def) {
            return std::any_of(def.elements.begin(), def.elements.end(), dotted);
        });
    });
}

} // namespace spice::query
