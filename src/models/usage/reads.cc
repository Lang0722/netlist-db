#include "models/usage/reads.h"

#include <algorithm>

#include "eval/expr.h"
#include "eval/scope_data.h"
#include "models/bin_rules.h"
#include "models/mos_line.h"
#include "spice/levels.h"
#include "spice/models.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// Whether `key`, the key of a `.param` assignment, defines a function
// (`f(a, b)`); `name` is then the name of the function
bool defines_function(string_view key, std::string& name) {
    std::vector<std::string> args;
    return function_key(key, name, args);
}

// Adds to `names` the functions that the statements under `level` define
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

// Adds to `names` the parameters that `expr` reads, each once. False when
// it calls one of `functions`: the body of a function reads the parameters
// of the level that holds it, which depends on the levels above.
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

// A parameter that a subckt binds for its instances: a default of its
// `.subckt` line or a `.param` of its body (not of its `.if` blocks)
struct Definition {
    std::string key; // in lower case
    ValueRef value;
};

// The parameters that `def` binds, without the functions that it defines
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

// The definition of the subckt `name` that the lines of a level which
// sees `defs` (from the top down) find: the nearest one
const SubcktDef* nearest_subckt(const std::vector<const Level*>& defs, string_view name) {
    std::string key = subckt_key(name);
    for (std::size_t k = defs.size(); k-- > 0;) {
        if (const SubcktDef* def = defs[k]->find_subckt_key(key)) return def;
    }
    return nullptr;
}

} // namespace

void ReadFinder::NameList::add(const Names& names) {
    for (const std::string& name : names) {
        if (seen.insert(name).second) order.push_back(name);
    }
}

ReadFinder::ReadFinder(const Level& top, ParHier parhier, Selector& selector, Lists& lists)
    : parhier_(parhier), selector_(selector), lists_(lists) {
    add_function_names(top, functions_);
}

const Reads* ReadFinder::reads_on_path(const SubcktDef& def, const InstancePath& path,
                                       ListNumber list) {
    auto& of_def = found_[&def];
    auto known = of_def.find(list);
    if (known != of_def.end()) return known->second.get();
    Definitions above;
    for (const PathLevel& level : path) {
        above.push_back(level.level);
        above.insert(above.end(), level.branches->begin(), level.branches->end());
    }
    return reads(def, above, list);
}

// What the contents of `def` read, for an instance of it under a level
// whose lines see the definitions `on_path`, with the number `list`
const Reads* ReadFinder::reads(const SubcktDef& def, const Definitions& on_path,
                               ListNumber list) {
    auto& of_def = found_[&def];
    auto known = of_def.find(list);
    if (known != of_def.end()) return known->second.get();
    // a subckt that instantiates itself, or too deep a hierarchy
    bool reading = std::find(reading_.begin(), reading_.end(), &def) != reading_.end();
    if (reading || reading_.size() >= kMaxHierarchyDepth) return nullptr;
    reading_.push_back(&def);
    std::unique_ptr<Reads> found = find_reads(def, on_path, list);
    reading_.pop_back();
    return (found_[&def][list] = std::move(found)).get();
}

std::unique_ptr<Reads> ReadFinder::find_reads(const SubcktDef& def, const Definitions& on_path,
                                              ListNumber list) {
    NameList all;
    std::vector<Definition> definitions = definitions_of(def);
    for (const Definition& definition : definitions) {
        const Names* read = names(definition.value);
        if (read == nullptr) return nullptr;
        all.add(*read);
    }
    Definitions inner = on_path;
    inner.push_back(&def.body);
    if (!lines_read(def.body, inner, lists_.below(list, def.body), all)) return nullptr;

    auto reads = std::make_unique<Reads>();
    reads->in_conditions = all.in_conditions;
    reads->outside = all.order;
    if (parhier_ == ParHier::Local) {
        // The closest definition is used: one of this level hides those
        // above. But a text that reads its own name reads it at the level
        // above, so that name stays a read from outside. A name that is
        // defined twice on the level stays outside when one of its texts
        // reads it: an extra name outside costs only a miss of the memo.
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

// Adds to `all` what the lines of `level` read, and what its `.if` blocks
// read in all their branches (any of them can be active). False when that
// is not known: so also for a branch with models or subckts, as what the
// lines of the level see then depends on the branch. `inner`: the
// definitions that the lines of the level see, and `inner_list` their
// number.
bool ReadFinder::lines_read(const Level& level, const Definitions& inner, ListNumber inner_list,
                            NameList& all) {
    auto add = [&](const Names* read) {
        if (read != nullptr) all.add(*read);
        return read != nullptr;
    };
    for (const ElementLine& line : level.elements) {
        if (line.kind() == RecordKind::Mosfet) {
            if (!mosfet_reads(line, inner, all)) return false;
        } else if (line.kind() == RecordKind::SubcktCall) {
            const SubcktCall& x = line.subckt_call();
            for (const KeyValue& kv : x.params) {
                if (!add(names(value_ref(*line.file, kv.value)))) return false;
            }
            const SubcktDef* child = nearest_subckt(inner, line.text(x.subckt));
            if (child == nullptr) continue;
            const Reads* below = reads(*child, inner, inner_list);
            if (below == nullptr) return false;
            all.add(below->outside);
            all.in_conditions = all.in_conditions || below->in_conditions;
        }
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
            if (!lines_read(inside, inner, inner_list, all)) return false;
        }
    }
    return true;
}

// Adds to `all` what the MOSFET line `line` reads, at a level whose lines
// see the definitions `inner`. False when that is not known.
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
    // The ranges of the bins that it may use, read where each is defined:
    // those of the top level read the parameters of the top level (the
    // same everywhere), those of this subckt its own. Those of an instance
    // above it read the parameters of that instance, which are not
    // followed: not known.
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

// The parameters that `value` reads (null: not known)
const ReadFinder::Names* ReadFinder::names(ValueRef value) {
    static const Names kNone;
    return value.is_number ? &kNone : text_names(value.expr);
}

// The parameters that the expression `text` reads (null: not known). An
// expression that is not valid reads nothing: it is an error wherever it
// is.
const ReadFinder::Names* ReadFinder::text_names(string_view text) {
    auto known = names_.find(text);
    if (known != names_.end()) return known->second.get();
    auto read = std::make_unique<Names>();
    Expr tree;
    EvalError error;
    if (parse_expr(text, tree, error) && !add_names_read(tree, functions_, *read)) read.reset();
    return (names_[text] = std::move(read)).get();
}

// The parameters that the ranges of the bin `model` read (null: not known)
const ReadFinder::Names* ReadFinder::limit_names(const Item<Model>& model) {
    auto known = limit_names_.find(&model);
    if (known != limit_names_.end()) return known->second.get();
    auto all = std::make_unique<NameList>();
    for (const KeyValue& kv : model->params) {
        if (!is_limit(model.text(kv.key))) continue;
        const Names* read = names(value_ref(*model.file, kv.value));
        if (read == nullptr) {
            all.reset();
            break;
        }
        all->add(*read);
    }
    std::unique_ptr<Names> found;
    if (all) found = std::make_unique<Names>(std::move(all->order));
    return (limit_names_[&model] = std::move(found)).get();
}

} // namespace spice
