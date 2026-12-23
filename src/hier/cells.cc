// When two instances have the same contents.
//
// The contents decide, at the end of an instance that was read (`new_cell`).
// Before that, the key of an instance tells whether the walk must read it: two
// instances with one key have the same contents. An instance with another key
// is read, and its contents can still be those of a known cell, so a key may
// hold more than is needed, never less. What a reader finds in an instance of
// `D`, made by the line `x`, follows from:
//  (1) `D`;
//  (2) the definitions that the lines in and below it find by name;
//  (3) the value of each expression in and below it;
//  (4) the subckts open above it (Recursive) and its depth (TooDeep, and the
//      far reads, which the walk reports);
//  (5) where it is created, for a call that follows the creation-order rule
//      of `.param` functions (hier/order.h).
// Every key holds `D` and the depth of `x`. An instance of a definition that a
// path can re-enter (hier/reentrant.h), and one in or below which the rule of
// (5) was asked, are always read. For (2) and (3):
//  - hier/reads.h finds the names that the contents of `D` read at its level
//    or above, and the subckts that they find above it. The key holds the
//    number of the list of models that `x` sees, and the values of these names
//    as passed on `x` or seen from `x`. A condition compares exactly, so a
//    parameter can have another value there: where a condition reads, the key
//    holds that value too. It holds the names of the values passed that replace
//    a text of `D`, as a reader can evaluate each parameter in effect.
//  - Where these names are not known, the key holds the context of `x` and all
//    the values passed. An instance that can change anything below it
//    (`has_own_context`) gets a new context, any other keeps the one above: two
//    lines with one context are under one instance, and see the same
//    definitions and parameters.
#include "hier/cells.h"

#include <string>
#include <utility>

#include "text/chars.h"
#include "text/number_text.h"

namespace spice {

namespace {

// Past this the keys are forgotten: the walk then reads more, and finds the
// same cells.
constexpr std::size_t kMaxKeys = std::size_t{1} << 22;

// The line passes values, or the definition binds parameters, defines
// functions, models or subckts, or has `.if` blocks. Otherwise the levels
// below see what the level above sees.
bool has_own_context(const SubcktCall& x, const SubcktDef& def) {
    const Level& body = def.body;
    return !x.params.empty() || !def.def->params.empty() || !body.params.empty() ||
           !body.functions.empty() || !body.models.empty() || !body.subckts.empty() ||
           !body.blocks.empty();
}

// The value, or its error
void add_value(Digest& key, const EvalResult& value) {
    key.add(value.ok ? 1 : 2);
    if (value.ok) {
        key.add(bits_of(value.value));
    } else {
        key.add(value.error.message());
    }
}

} // namespace

CellWalk::CellWalk(const Netlist& netlist, bool values, bool share, const SweepPoint& point)
    : HierarchyWalk(netlist, point), share_(share), reentrant_(netlist),
      reads_(netlist.top, top().scope.parhier(), values), models_(false) {}

CellWalk::~CellWalk() = default;

void CellWalk::passed(const ElementLine&, const ParamScope&) {}
void CellWalk::called(const ElementLine&, CellId) {}

void CellWalk::run(const SubcktDef* root) {
    open_.assign(1, Open{});
    HierarchyWalk::run(root);
    root_ = root == nullptr ? open_[0].cell : open_[0].children[0].cell;
}

void CellWalk::follow(const ElementLine* line, const SubcktDef& def) {
    const std::uint64_t asked = order().asked();
    const LevelScope made = instance_scope(scope(), def, line);
    if (line != nullptr) passed(*line, made.scope);
    const auto [known_def, first] = repeats_.try_emplace(&def);
    Repeats& repeats = known_def->second;
    if (first) repeats.reentrant = reentrant_.holds(def);
    const bool by_key = share_ && line != nullptr && repeats.by_key();
    Digest::Value key;
    if (by_key) {
        key = key_of(*line, def, made.scope);
        const auto known = by_key_.find(key);
        if (known != by_key_.end()) {
            ++repeats.found;
            add_child(line, known->second);
            return;
        }
        ++repeats.missed;
    }

    open_level(line, def, made.active);
    read(line, def, made);
    const CellId cell = open_.back().cell;
    open_.pop_back();
    add_child(line, cell);

    // A value computed with the creation order depends on where the instance is
    if (!by_key || order().asked() != asked) return;
    if (by_key_.size() >= kMaxKeys) by_key_.clear();
    by_key_.emplace(key, cell);
}

// Adds the instance of `def` that `line` makes to `open_`.
void CellWalk::open_level(const ElementLine* line, const SubcktDef& def,
                          const ActiveBranches& active) {
    const Open& here = open_.back();
    Open below;
    below.context = here.context;
    if (line == nullptr || has_own_context(line->subckt_call(), def)) below.context = ++contexts_;
    below.models = here.models;
    below.cards_read = here.cards_read;
    auto add_level = [&](const Level& level, const std::vector<const Level*>& branches) {
        below.models = models_.with_branches(below.models, level, branches);
        below.cards_read = below.cards_read || reads_.cards_read(level);
    };
    if (line == nullptr) {
        // The text parents of the subckt where the walk starts
        for (std::size_t k = 1; k < path().size(); ++k) {
            add_level(*path()[k].level, *path()[k].branches);
        }
    }
    add_level(def.body, active.branches);
    open_.push_back(std::move(below));
}

void CellWalk::add_child(const ElementLine* line, CellId cell) {
    open_.back().children.push_back(Child{line, cell});
    if (line != nullptr) called(*line, cell);
}

// Of the instance of `def` that `line` makes, with the parameters `child`
// (see the top).
Digest::Value CellWalk::key_of(const ElementLine& line, const SubcktDef& def,
                               const ParamScope& child) {
    const Open& here = open_.back();
    const Reads* reads = here.cards_read ? nullptr : reads_.reads_on_path(def, path());
    Digest key;
    key.add_pointer(&def);
    key.add(path().size());
    key.add(here.models);
    key.add_pointer(reads);
    if (reads == nullptr) key.add(here.context);
    const bool in_conditions = reads == nullptr || reads->in_conditions;
    EvalResult bound;
    auto add_binding = [&](const ParamScope& level, const std::string& name, bool in_condition) {
        if (level.binding(name, in_condition, bound)) {
            add_value(key, bound);
        } else {
            key.add(0);
        }
    };
    for (const KeyValue& kv : line.subckt_call().params) {
        const std::string name = ascii_lower(line.text(kv.key));
        if (is_multiplier(name)) continue;
        if (reads != nullptr && reads->all.count(name) == 0) {
            if (reads->texts.count(name) != 0) key.add(name);
            continue;
        }
        key.add(name);
        add_value(key, child.get(name));
        if (in_conditions) add_binding(child, name, true);
    }
    if (reads == nullptr) return key.value();
    key.add(std::string_view()); // the end of the values passed
    for (const std::string& name : reads->outside) {
        add_binding(scope(), name, false);
        if (in_conditions) add_binding(scope(), name, true);
    }
    return key.value();
}

bool CellWalk::new_cell(Digest content) {
    Open& level = open_.back();
    content.add_pointer(path().back().def);
    for (const Child& child : level.children) {
        content.add_pointer(child.line);
        content.add(child.cell);
    }
    content.add(level.children.size());

    const auto next = static_cast<CellId>(cell_count());
    level.cell = share_ ? by_content_.emplace(content.value(), next).first->second : next;
    if (level.cell != next) return false;
    for (const Child& child : level.children) children_.push_back(child.cell);
    first_child_.push_back(children_.size());
    return true;
}

std::vector<Count> CellWalk::copies(const std::vector<CellId>& roots) const {
    std::vector<Count> copies(cell_count(), 0);
    for (CellId cell : roots) ++copies[cell];
    // A cell comes after its children, so its own count is complete here.
    for (std::size_t cell = copies.size(); cell-- > 0;) {
        if (copies[cell] == 0) continue;
        for (std::size_t k = first_child_[cell]; k < first_child_[cell + 1]; ++k) {
            Count& below = copies[children_[k]];
            below = add_counts(below, copies[cell]);
        }
    }
    return copies;
}

} // namespace spice
