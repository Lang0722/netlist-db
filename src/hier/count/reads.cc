// What the contents of a subckt read, found from the texts of its lines.
#include "hier/count/reads.h"

#include <algorithm>

#include "eval/expr.h"
#include "eval/scope_data.h"
#include "models/bin_rules.h"
#include "models/mos_line.h"
#include "parse/value_faults.h"
#include "spice/levels.h"
#include "spice/models.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// A `.param` key `f(a, b)`; `name` is then `f`.
bool defines_function(string_view key, std::string& name) {
    std::vector<std::string> args;
    return function_key(key, name, args);
}

void add_function_names(const Level& level, std::unordered_set<std::string>& names) {
    std::string name;
    for (const Item<KeyValue>& param : level.params) {
        if (defines_function(param.text(param->key), name)) names.insert(name);
    }
    for (const Item<ParamFunction>& function : level.functions) {
        names.insert(ascii_lower(function.text(function->name)));
    }
    for (const SubcktDef& def : level.subckts) {
        for (const KeyValue& kv : def.def->params) {
            if (defines_function(text_of(def.file->text, kv.key), name)) names.insert(name);
        }
        add_function_names(def.body, names);
    }
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) add_function_names(branch.level, names);
    }
}

// Each name once. False on a call of one of `functions`: a function body
// reads the parameters of the level that holds it, which depends on the
// levels above.
bool add_names_read(const Expr& expr, const std::unordered_set<std::string>& functions,
                    std::vector<std::string>& names) {
    if (expr.kind == Expr::Kind::Name) {
        if (std::find(names.begin(), names.end(), expr.name) == names.end()) {
            names.push_back(expr.name);
        }
        return true;
    }
    if (expr.kind == Expr::Kind::Call && functions.count(expr.name) != 0) return false;
    for (const Expr& part : expr.parts) {
        if (!add_names_read(part, functions, names)) return false;
    }
    return true;
}

// A default of a `.subckt` line or a `.param` of its body (not of its `.if`
// blocks).
struct Definition {
    std::string key; // in lower case
    ValueRef value;
};

// Without the functions that `def` defines.
std::vector<Definition> definitions_of(const SubcktDef& def) {
    std::vector<Definition> definitions;
    std::string function;
    auto add = [&](string_view key, ValueRef value) {
        if (!defines_function(key, function)) definitions.push_back({ascii_lower(key), value});
    };
    for (const KeyValue& kv : def.def->params) {
        add(text_of(def.file->text, kv.key), value_ref(*def.file, kv.value));
    }
    for (const Item<KeyValue>& param : def.body.params) {
        add(param.text(param->key), value_ref(*param.file, param->value));
    }
    return definitions;
}

// The nearest definition of the subckt `key` in `defs` (from the top down).
const SubcktDef* nearest_subckt(const std::vector<const Level*>& defs, const std::string& key) {
    for (std::size_t k = defs.size(); k-- > 0;) {
        if (const SubcktDef* def = defs[k]->find_subckt_key(key)) return def;
    }
    return nullptr;
}

// Adds the subckt names, as keys, that `level` and the levels below it
// define.
void add_defined(const Level& level, std::unordered_set<std::string>& keys) {
    for (const SubcktDef& def : level.subckts) {
        keys.insert(subckt_key(def.name()));
        add_defined(def.body, keys);
    }
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) add_defined(branch.level, keys);
    }
}

// Adds the subckt names, as keys, that the definitions of `level`, a level
// that every instance path sees (the top level or an active branch of it),
// define inside them.
void add_scoped(const Level& level, std::unordered_set<std::string>& keys) {
    for (const SubcktDef& def : level.subckts) add_defined(def.body, keys);
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) add_scoped(branch.level, keys);
    }
}

} // namespace

void ReadFinder::NameList::add(const Names& names) {
    for (const std::string& name : names) {
        if (seen.insert(name).second) order.push_back(name);
    }
}

ReadFinder::ReadFinder(const Level& top, ParHier parhier, Selector& selector, Lists& lists,
                       bool values)
    : parhier_(parhier), selector_(selector), lists_(lists), values_(values) {
    add_function_names(top, functions_);
    add_scoped(top, scoped_);
}

const Reads* ReadFinder::reads_on_path(const SubcktDef& def, const InstancePath& path,
                                       ListNumber list) {
    // Most subckts look up no scoped name: their reads hold on every path
    for (const Found& known : found_[&def][list]) {
        if (known.lookups.empty()) return known.reads.get();
    }
    Definitions above;
    for (const PathLevel& level : path) {
        above.push_back(level.level);
        above.insert(above.end(), level.branches->begin(), level.branches->end());
    }
    const Found* known = found(def, above, list);
    return known != nullptr ? known->reads.get() : nullptr;
}

// The reads found for lines that make the same lookups from `on_path`, or
// new ones. What the lines read follows from the definitions they see, so two
// paths with the same lookups give the same reads.
const ReadFinder::Found* ReadFinder::found(const SubcktDef& def, const Definitions& on_path,
                                           ListNumber list) {
    auto finds_the_same = [&](const Lookup& lookup) {
        return nearest_subckt(on_path, lookup.first) == lookup.second;
    };
    for (const Found& known : found_[&def][list]) {
        if (std::all_of(known.lookups.begin(), known.lookups.end(), finds_the_same)) {
            return &known;
        }
    }
    // A subckt that instantiates itself, or too deep a hierarchy.
    bool reading = std::find(reading_.begin(), reading_.end(), &def) != reading_.end();
    if (reading || reading_.size() >= kMaxHierarchyDepth) return nullptr;
    reading_.push_back(&def);
    Found fresh;
    fresh.reads = find_reads(def, on_path, list, fresh.lookups);
    reading_.pop_back();
    std::vector<Found>& known = found_[&def][list];
    known.push_back(std::move(fresh));
    return &known.back();
}

// A lookup of the subckt `key` from the lines of the subckt whose body ends
// `inner`, which finds `def`: kept when it can find another definition from
// another place, and its body does not define it.
void ReadFinder::add_lookup(const Definitions& inner, const std::string& key,
                            const SubcktDef* def, std::vector<Lookup>& lookups) const {
    if (scoped_.count(key) == 0 || inner.back()->find_subckt_key(key) != nullptr) return;
    auto same = [&](const Lookup& lookup) { return lookup.first == key; };
    if (std::none_of(lookups.begin(), lookups.end(), same)) lookups.emplace_back(key, def);
}

std::unique_ptr<Reads> ReadFinder::find_reads(const SubcktDef& def, const Definitions& on_path,
                                              ListNumber list, std::vector<Lookup>& lookups) {
    NameList all;
    std::vector<Definition> definitions = definitions_of(def);
    for (const Definition& definition : definitions) {
        const Names* read = names(definition.value);
        if (read == nullptr) return nullptr;
        all.add(*read);
    }
    Definitions inner = on_path;
    inner.push_back(&def.body);
    if (!lines_read(def.body, inner, lists_.below(list, def.body), all, lookups)) return nullptr;

    auto reads = std::make_unique<Reads>();
    reads->in_conditions = all.in_conditions;
    reads->outside = all.order;
    if (parhier_ == ParHier::Local) {
        // A definition of this level hides those above, except for a text
        // that reads its own name, which reads it above. A name defined twice
        // here stays outside when one of its texts reads it: an extra name
        // outside costs only a memo miss.
        std::unordered_set<std::string> here;
        for (const Definition& definition : definitions) here.insert(definition.key);
        for (const Definition& definition : definitions) {
            const Names& read = *names(definition.value);
            if (std::find(read.begin(), read.end(), definition.key) != read.end()) {
                here.erase(definition.key);
            }
        }
        Names& outside = reads->outside;
        auto is_here = [&](const std::string& name) { return here.count(name) != 0; };
        outside.erase(std::remove_if(outside.begin(), outside.end(), is_here), outside.end());
    }
    reads->all = std::move(all.seen);
    return reads;
}

// What the lines of `level` read, with all the branches of its `.if`
// blocks (any can be active). False when not known, also for a branch with
// models or subckts: what the lines see then depends on the branch.
// `inner`: the definitions the lines see, the body of the subckt being read
// last; `inner_list`: the number of those with models. `lookups` gets the
// subckts that the X lines find above that body.
bool ReadFinder::lines_read(const Level& level, const Definitions& inner, ListNumber inner_list,
                            NameList& all, std::vector<Lookup>& lookups) {
    auto add = [&](const Names* read) {
        if (read != nullptr) all.add(*read);
        return read != nullptr;
    };
    auto add_values = [&](const ElementLine& line) {
        bool known = true;
        for_each_value(*line.scope, line.record, [&](const Value& value) {
            if (known && value.is_set()) known = add(names(value_ref(*line.file, value)));
        });
        return known;
    };
    for (const ElementLine& line : level.elements) {
        if (line.kind() == RecordKind::SubcktCall) {
            const SubcktCall& x = line.subckt_call();
            for (const KeyValue& kv : x.params) {
                if (!add(names(value_ref(*line.file, kv.value)))) return false;
            }
            std::string key = subckt_key(line.text(x.subckt));
            const SubcktDef* child = nearest_subckt(inner, key);
            add_lookup(inner, key, child, lookups);
            if (child == nullptr) continue;
            const Found* below = found(*child, inner, inner_list);
            if (below == nullptr || below->reads == nullptr) return false;
            all.add(below->reads->outside);
            all.in_conditions = all.in_conditions || below->reads->in_conditions;
            for (const Lookup& lookup : below->lookups) {
                add_lookup(inner, lookup.first, lookup.second, lookups);
            }
            continue;
        }
        if (line.kind() == RecordKind::Mosfet && !mosfet_reads(line, inner, all)) return false;
        if (values_ && !add_values(line)) return false;
    }
    std::string function;
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) {
            const Level& inside = branch.level;
            if (!inside.models.empty() || !inside.subckts.empty()) return false;
            if (branch.has_condition) {
                if (!add(text_names(branch.condition))) return false;
                all.in_conditions = true;
            }
            for (const Item<KeyValue>& param : inside.params) {
                if (defines_function(param.text(param->key), function)) continue;
                if (!add(names(value_ref(*param.file, param->value)))) return false;
            }
            if (!lines_read(inside, inner, inner_list, all, lookups)) return false;
        }
    }
    return true;
}

// False when not known.
bool ReadFinder::mosfet_reads(const ElementLine& line, const Definitions& inner, NameList& all) {
    auto names_model = [&](const std::string& key) {
        for (const Level* level : inner) {
            if (selector_.index(*level).names(key)) return true;
        }
        return false;
    };
    MosLine mos(line, names_model);
    for (const ValueRef& value : mos.size_values()) {
        const Names* read = names(value);
        if (read == nullptr) return false;
        all.add(*read);
    }
    // The ranges of the bins it may use, read where each is defined: the top
    // level's are the same everywhere, this subckt's read its own. Those of
    // an instance in between read parameters that are not followed: not known.
    std::string name = ascii_lower(mos.model_name());
    std::size_t last = inner.size() - 1;
    for (std::size_t depth = 1; depth < inner.size(); ++depth) {
        const ModelIndex& index = selector_.index(*inner[depth]);
        auto bins = index.bins.find(name);
        if (bins == index.bins.end()) continue;
        for (const Bin& bin : bins->second) {
            const Names* read = limit_names(*bin.model);
            if (read == nullptr || (depth < last && !read->empty())) return false;
            all.add(*read);
        }
    }
    return true;
}

// Null when not known.
const ReadFinder::Names* ReadFinder::names(ValueRef value) {
    return value.is_number ? &no_names_ : text_names(value.expr);
}

// Null when not known. An invalid expression reads nothing: it is an
// error wherever it is.
const ReadFinder::Names* ReadFinder::text_names(string_view text) {
    auto known = names_.find(text);
    if (known != names_.end()) return known->second.get();
    auto read = std::make_unique<Names>();
    Expr tree;
    EvalError error;
    if (parse_expr(text, tree, error) && !add_names_read(tree, functions_, *read)) read.reset();
    return (names_[text] = std::move(read)).get();
}

// Null when not known.
const ReadFinder::Names* ReadFinder::limit_names(const Item<Model>& model) {
    auto known = limit_names_.find(&model);
    if (known != limit_names_.end()) return known->second.get();
    NameList all;
    for (const KeyValue& kv : model->params) {
        if (!is_limit(model.text(kv.key))) continue;
        const Names* read = names(value_ref(*model.file, kv.value));
        if (read == nullptr) {
            limit_names_[&model] = nullptr;
            return nullptr;
        }
        all.add(*read);
    }
    std::unique_ptr<Names>& found = limit_names_[&model];
    found = std::make_unique<Names>(std::move(all.order));
    return found.get();
}

} // namespace spice
