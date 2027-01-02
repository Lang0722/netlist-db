// The definitions of a netlist by name.
#include "hier/roots.h"

#include <set>
#include <utility>

#include "text/chars.h"
#include "text/close_names.h"

namespace spice {

namespace {

using std::string_view;

// The definition of `key` written at `level`: its own, else that of the
// first of its branches that has one.
const SubcktDef* written_at(const Level& level, const std::string& key) {
    if (const SubcktDef* def = level.find_subckt_key(key)) return def;
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) {
            if (const SubcktDef* def = written_at(branch.level, key)) return def;
        }
    }
    return nullptr;
}

// The definitions written at `level`, and inside them.
void add_definitions(const Level& level, std::vector<const SubcktDef*>& defs) {
    for (const SubcktDef& def : level.subckts) {
        defs.push_back(&def);
        add_definitions(def.body, defs);
    }
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) add_definitions(branch.level, defs);
    }
}

// The definitions that a name can give: of a name written more than once at
// a level, the one `written_at` gives.
std::vector<const SubcktDef*> named_definitions(const Netlist& netlist) {
    std::vector<const SubcktDef*> named;
    std::set<std::pair<const SubcktDef*, std::string>> seen; // the parent and the name
    for (const SubcktDef* def : all_definitions(netlist)) {  // (in the order of `written_at`)
        if (seen.emplace(def->parent, subckt_key(def->name())).second) named.push_back(def);
    }
    return named;
}

// `rest` read from `level`: the whole as a name, else a name up to a `>`
// and the rest inside the definition it names.
const SubcktDef* find_qualified(const Level& level, string_view rest) {
    if (const SubcktDef* def = written_at(level, subckt_key(rest))) return def;
    for (std::size_t gt = rest.find('>'); gt != string_view::npos; gt = rest.find('>', gt + 1)) {
        const SubcktDef* outer = written_at(level, subckt_key(rest.substr(0, gt)));
        if (outer == nullptr) continue;
        if (const SubcktDef* def = find_qualified(outer->body, rest.substr(gt + 1))) return def;
    }
    return nullptr;
}

} // namespace

std::vector<const SubcktDef*> all_definitions(const Netlist& netlist) {
    std::vector<const SubcktDef*> defs;
    add_definitions(netlist.top, defs);
    return defs;
}

std::string qualified_name(const SubcktDef& def) {
    std::string name(def.name());
    for (const SubcktDef* p = def.parent; p != nullptr; p = p->parent) {
        name.insert(0, ">").insert(0, p->name());
    }
    return name;
}

FoundDefinition find_definition(const Netlist& netlist, string_view name) {
    name = trim_end(trim_start(name));
    std::string key = subckt_key(name);
    std::vector<const SubcktDef*> defs = named_definitions(netlist);
    FoundDefinition found;
    found.def = written_at(netlist.top, key);
    if (found.def == nullptr) {
        std::vector<const SubcktDef*> nested;
        for (const SubcktDef* def : defs) {
            if (def->parent != nullptr && subckt_key(def->name()) == key) nested.push_back(def);
        }
        if (nested.size() == 1) found.def = nested.front();
        if (nested.size() > 1) {
            found.result = FoundDefinition::Result::Ambiguous;
            for (const SubcktDef* def : nested) found.names.push_back(qualified_name(*def));
            return found;
        }
    }
    bool qualified = name.find('>') != string_view::npos;
    if (found.def == nullptr && qualified) found.def = find_qualified(netlist.top, name);
    if (found.def != nullptr) {
        found.result = FoundDefinition::Result::Found;
        return found;
    }
    std::vector<std::string> qualified_names;
    qualified_names.reserve(defs.size());
    for (const SubcktDef* def : defs) qualified_names.push_back(qualified_name(*def));
    std::vector<NameChoice> choices;
    for (std::size_t k = 0; k < defs.size(); ++k) {
        string_view compared = qualified ? string_view(qualified_names[k]) : defs[k]->name();
        choices.push_back(NameChoice{compared, qualified_names[k]});
    }
    found.names = closest_names(name, choices);
    return found;
}

} // namespace spice
