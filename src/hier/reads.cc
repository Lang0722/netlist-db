// What the contents of a subckt read, found from the texts of its lines.
#include "hier/reads.h"

#include <algorithm>

#include "eval/expr.h"
#include "eval/scope_data.h"
#include "models/bin_rules.h"
#include "models/mos_line.h"
#include "netlist/level_walk.h"
#include "parse/value_faults.h"
#include "spice/levels.h"
#include "spice/models.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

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

// A default of a `.subckt` line, or a `.param` of its body
struct Definition {
    std::string key; // in lower case
    ValueRef value;
    bool in_branch = false; // of an `.if` block: it can be inactive
};

std::vector<Definition> definitions_of(const SubcktDef& def) {
    std::vector<Definition> definitions;
    for (const KeyValue& kv : def.def->params) {
        definitions.push_back({ascii_lower(text_of(def.file->text, kv.key)),
                               value_ref(*def.file, kv.value), false});
    }
    for_each_branch(def.body, [&](const Level& level) {
        for (const Item<KeyValue>& param : level.params) {
            definitions.push_back({ascii_lower(param.text(param->key)),
                                   value_ref(*param.file, param->value), &level != &def.body});
        }
    });
    return definitions;
}

// The nearest definition of the subckt `key` in `defs` (from the top down).
const SubcktDef* nearest_subckt(const std::vector<const Level*>& defs, const std::string& key) {
    for (std::size_t k = defs.size(); k-- > 0;) {
        if (const SubcktDef* def = defs[k]->find_subckt_key(key)) return def;
    }
    return nullptr;
}

} // namespace

bool ReadFinder::NameList::add(const Names* names) {
    if (names == nullptr) return false;
    for (const std::string& name : *names) {
        if (seen.insert(name).second) order.push_back(name);
    }
    return true;
}

ReadFinder::ReadFinder(const Level& top, ParHier parhier, bool values)
    : parhier_(parhier), values_(values) {
    // What the definitions define, not the top level or a branch of it, which
    // every instance path sees
    for_each_branch(top, [&](const Level& branch) {
        for (const SubcktDef& def : branch.subckts) {
            for_each_level(def.body, [&](const Level& level) {
                for (const Item<ParamFunction>& function : level.functions) {
                    functions_.insert(ascii_lower(function.text(function->name)));
                }
                for (const SubcktDef& inner : level.subckts) {
                    scoped_.insert(subckt_key(inner.name()));
                }
            });
        }
    });
}

const Reads* ReadFinder::reads_on_path(const SubcktDef& def, const InstancePath& path) {
    // Most subckts look up no scoped name: their reads hold on every path
    for (const Found& known : found_[&def]) {
        if (known.lookups.empty()) return known.reads.get();
    }
    Definitions above;
    for (const PathLevel& level : path) {
        above.push_back(level.level);
        above.insert(above.end(), level.branches->begin(), level.branches->end());
    }
    const Found* known = found(def, above);
    return known != nullptr ? known->reads.get() : nullptr;
}

bool ReadFinder::cards_read(const Level& level) {
    const Names* names = card_names(level);
    return names == nullptr || !names->empty();
}

// The reads found for lines that make the same lookups from `on_path`, or
// new ones. What the lines read follows from the definitions they find, so two
// paths with the same lookups give the same reads.
const ReadFinder::Found* ReadFinder::found(const SubcktDef& def, const Definitions& on_path) {
    auto finds_the_same = [&](const Lookup& lookup) {
        return nearest_subckt(on_path, lookup.first) == lookup.second;
    };
    for (const Found& known : found_[&def]) {
        if (std::all_of(known.lookups.begin(), known.lookups.end(), finds_the_same)) {
            return &known;
        }
    }
    if (depth_ >= kMaxHierarchyDepth) return nullptr;
    ++depth_;
    Found fresh;
    fresh.reads = find_reads(def, on_path, fresh.lookups);
    --depth_;
    std::vector<Found>& known = found_[&def];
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
                                              std::vector<Lookup>& lookups) {
    NameList all;
    const std::vector<Definition> definitions = definitions_of(def);
    for (const Definition& definition : definitions) {
        if (!all.add(names(definition.value))) return nullptr;
    }
    if (!all.add(card_names(def.body))) return nullptr;
    Definitions inner = on_path;
    inner.push_back(&def.body);
    if (!lines_read(def.body, inner, all, lookups)) return nullptr;

    auto reads = std::make_unique<Reads>();
    reads->in_conditions = all.in_conditions;
    reads->outside = all.order;
    for (const Definition& definition : definitions) {
        if (!definition.value.is_number) reads->texts.insert(definition.key);
    }
    if (parhier_ == ParHier::Local) {
        // A definition of this level hides those above, but not one of a
        // branch, which can be inactive, and not from a text that reads its
        // own name, which reads it above.
        std::unordered_set<std::string> here;
        for (const Definition& definition : definitions) {
            if (!definition.in_branch) here.insert(definition.key);
        }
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

// What the lines and the conditions of `level` read, with all the branches of
// its `.if` blocks: any can be active. False when not known, also for a branch with subckts:
// what the lines find then depends on the branch. `inner`: the definitions the
// lines see, the body of the subckt being read last. `lookups` gets the
// subckts that the X lines find above that body.
bool ReadFinder::lines_read(const Level& level, const Definitions& inner, NameList& all,
                            std::vector<Lookup>& lookups) {
    for (const ElementLine& line : level.elements) {
        const bool known = line.kind() == RecordKind::SubcktCall
                               ? subckt_reads(line, inner, all, lookups)
                               : element_reads(line, all);
        if (!known) return false;
    }
    if (values_) {
        for (const auto* voltages : {&level.initial_conditions, &level.nodesets}) {
            for (const Item<NodeVoltage>& voltage : *voltages) {
                if (!all.add(names(value_ref(*voltage.file, voltage->value)))) return false;
            }
        }
    }
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) {
            const Level& inside = branch.level;
            if (!inside.subckts.empty()) return false;
            if (branch.has_condition) {
                if (!all.add(text_names(branch.condition))) return false;
                all.in_conditions = true;
            }
            if (!lines_read(inside, inner, all, lookups)) return false;
        }
    }
    return true;
}

// What an X line passes, and what the instance that it makes reads from above.
bool ReadFinder::subckt_reads(const ElementLine& line, const Definitions& inner, NameList& all,
                              std::vector<Lookup>& lookups) {
    const SubcktCall& x = line.subckt_call();
    for (const KeyValue& kv : x.params) {
        if (!all.add(names(value_ref(*line.file, kv.value)))) return false;
    }
    const std::string key = subckt_key(line.text(x.subckt));
    const SubcktDef* child = nearest_subckt(inner, key);
    add_lookup(inner, key, child, lookups);
    if (child == nullptr) return true;
    const Found* below = found(*child, inner);
    if (below == nullptr || below->reads == nullptr) return false;
    all.add(&below->reads->outside);
    all.in_conditions = all.in_conditions || below->reads->in_conditions;
    for (const Lookup& lookup : below->lookups) {
        add_lookup(inner, lookup.first, lookup.second, lookups);
    }
    return true;
}

// The values of an element line, and the words that are a value when no card
// has their name.
bool ReadFinder::element_reads(const ElementLine& line, NameList& all) {
    bool known = true;
    auto add_word = [&](Span word) {
        if (word.is_set()) known = known && all.add(text_names(line.text(word)));
    };
    auto add_value = [&](const Value& value) {
        if (value.is_set()) known = known && all.add(names(value_ref(*line.file, value)));
    };
    if (line.kind() == RecordKind::Mosfet) {
        const Mosfet& mosfet = line.mosfet();
        for (Span word : mosfet.extra_nodes) add_word(word);
        add_word(mosfet.model);
        if (!values_) {
            for (const Value& place : mosfet.positional) add_value(place);
            for (const KeyValue& kv : mosfet.params) {
                if (size_key(line.text(kv.key)) != SizeKey::Other) add_value(kv.value);
            }
        }
    }
    if (values_) for_each_value(*line.scope, line.record, add_value);
    return known;
}

// Null when not known.
const ReadFinder::Names* ReadFinder::names(ValueRef value) {
    return value.is_number ? &no_names_ : text_names(value.expr, !value.quoted);
}

// Null when not known. An invalid expression reads nothing: it is an
// error wherever it is.
const ReadFinder::Names* ReadFinder::text_names(string_view text, bool can_vary) {
    auto& texts = names_[can_vary ? 1 : 0];
    auto known = texts.find(text);
    if (known != texts.end()) return known->second.get();
    auto read = std::make_unique<Names>();
    Expr tree;
    EvalError error;
    if (parse_expr(text, tree, error, can_vary) && !add_names_read(tree, functions_, *read)) {
        read.reset();
    }
    return (texts[text] = std::move(read)).get();
}

// What the model cards of `level` and of its branches read. Null when not
// known.
const ReadFinder::Names* ReadFinder::card_names(const Level& level) {
    auto known = card_names_.find(&level);
    if (known != card_names_.end()) return known->second.get();
    NameList all;
    bool all_known = true;
    for_each_branch(level, [&](const Level& branch) {
        for (const Item<Model>& card : branch.models) {
            for (const KeyValue& kv : card->params) {
                if (!values_ && !is_limit(card.text(kv.key))) continue;
                all_known = all_known && all.add(names(value_ref(*card.file, kv.value)));
            }
        }
    });
    std::unique_ptr<Names>& read = card_names_[&level];
    if (all_known) read = std::make_unique<Names>(std::move(all.order));
    return read.get();
}

} // namespace spice
