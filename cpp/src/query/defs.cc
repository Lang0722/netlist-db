#include "query/defs.h"

#include <algorithm>

#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string_view;

// The definition of the first run that `name` names in `scope`, or kNoDef
DefId def_in(const Database& db, DefId scope, string_view name) {
    Sym sym;
    if (!db.names.find(trim_end(trim_start(name)), sym)) return kNoDef;
    auto found = db.def_index.find(def_key(scope, sym));
    return found == db.def_index.end() ? kNoDef : found->second;
}

// The active definition that the qualified name `rest` names below
// `scope`: `rest` itself, else a definition named by the text before one
// of its `>`, then the rest below that one.
DefId find_qualified(const Database& db, DefId scope, string_view rest) {
    DefId here = def_in(db, scope, rest);
    if (here != kNoDef) return here;
    for (std::size_t at = rest.find('>'); at != string_view::npos; at = rest.find('>', at + 1)) {
        DefId outer = def_in(db, scope, rest.substr(0, at));
        if (outer == kNoDef) continue;
        DefId found = find_qualified(db, outer, rest.substr(at + 1));
        if (found != kNoDef) return found;
    }
    return kNoDef;
}

// `find_def` for a name that is not qualified
DefLookup find_plain_def(const Database& db, string_view name) {
    DefLookup result;
    Sym sym;
    if (!db.names.find(name, sym)) return result;
    auto top = db.def_index.find(def_key(kRoot, sym));
    if (top != db.def_index.end()) {
        result.kind = DefLookup::Kind::Found;
        result.def = top->second;
        return result;
    }
    std::vector<DefId> nested;
    for (std::uint32_t k = 1; k < db.defs.size(); ++k) {
        const Def& d = db.defs[k];
        if (d.name == sym && d.parent != kNoDef && def_active(db, DefId{k})) {
            nested.push_back(DefId{k});
        }
    }
    if (nested.size() == 1) {
        result.kind = DefLookup::Kind::Found;
        result.def = nested[0];
    } else if (nested.size() > 1) {
        result.kind = DefLookup::Kind::Ambiguous;
        // (two active definitions have different qualified names; each
        // name is kept once anyway)
        for (DefId id : nested) {
            std::string qualified = def_name(db, id);
            if (std::find(result.names.begin(), result.names.end(), qualified) ==
                result.names.end()) {
                result.names.push_back(std::move(qualified));
            }
        }
    }
    return result;
}

} // namespace

bool def_active(const Database& db, DefId id) {
    for (DefId at = id; at != kNoDef; at = db.def(at).parent) {
        const Def& d = db.def(at);
        if (d.alter != 0 || d.dup_of != kNoDef) return false;
    }
    return true;
}

DefLookup find_def(const Database& db, string_view name) {
    name = trim_end(trim_start(name));
    DefLookup plain = find_plain_def(db, name);
    if (plain.kind != DefLookup::Kind::NotFound || name.find('>') == string_view::npos) {
        return plain;
    }
    DefLookup qualified;
    qualified.def = find_qualified(db, kRoot, name);
    if (qualified.def != kNoDef) qualified.kind = DefLookup::Kind::Found;
    return qualified;
}

} // namespace spice::query
