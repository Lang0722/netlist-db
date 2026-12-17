// The counting walk, with a memo: an instance whose key was met before adds
// the counts kept for it.
//
// Two instances with one key have the same counts. What a reader counts in
// an instance of `D`, made by the line `x`, depends only on (CountReader):
//  (1) `D`;
//  (2) the definitions that the lines in and below it find for model and
//      subckt names: those on the instance path, with their active branches;
//  (3) the value of each expression evaluated in or below it (a MOSFET size,
//      a value passed, an `.if` condition, a bin limit);
//  (4) the subckts open above it (Recursive) and its depth (TooDeep);
//  (5) where it is created, for a call that follows the creation-order rule
//      of `.param` functions (hier/order.h).
// The key covers each:
//  (1) Both kinds of key hold the address of `D`.
//  (4) The instances of a definition that a path can re-enter
//      (count/reentrant.h) are never kept, so below a kept one no open subckt
//      comes again. A key holds the level of `x` when that level plus the
//      height seen for `D` passes kHspiceReadReach. Reading an instance
//      raises that height to its whole subtree, so a key without a level
//      finds only counts whose subtree stays within kHspiceReadReach of the
//      top: far from kMaxHierarchyDepth, and with no far read (each far read
//      is evaluated, so that `far_reads` is complete).
//  (2, 3) A `reads` key: count/reads.h finds, without evaluating, the names
//      that the contents of `D` read at its level or above (`Reads::all`),
//      and those that come from above it (`Reads::outside`). One Reads holds
//      for the instances whose lines see the same models (`Lists` of the
//      levels with models) and find the same subckts (the names that the X
//      lines in and under `D` look up above it), so the key holds the Reads,
//      the value of each passed value that is read, and the binding seen from
//      `x` of each outside name. A condition compares exactly, so a parameter
//      can have another value there: where a condition reads, the key holds
//      that value too. The `.param` statements and defaults of `D` are its
//      own texts, evaluated from these, so every expression below has one
//      value. When the reads
//      cannot be known (`ReadFinder::reads_on_path` gives null), the key is
//      a `context` key.
//  (2, 3) A `context` key holds every value passed on `x`, as a value and as
//      a condition reads it, and the context of the level of `x`. An instance
//      that can change anything below it (`has_own_context`) gets a new
//      context, any other keeps the one above; where a walk starts gets a new
//      one too. So two levels with one context are under one instance and see
//      the same definitions and parameters.
//  (5) An instance in or below which the rule was asked is not kept.
// The memo forgets entries (seldom repeated, or all when too big): it then
// misses more and counts the same. Lists, contexts, reads and the memo stay
// valid from one run to the next: the top level is the same in each.
#include "hier/count.h"

#include <algorithm>
#include <utility>

#include "hier/count/reentrant.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

constexpr std::uint64_t kReadsKey = 0;
constexpr std::uint64_t kContextKey = 1;
constexpr std::uint64_t kNoLevel = ~std::uint64_t{0};
constexpr std::size_t kUsualKeySize = 96; // bytes: one allocation for most keys

void add(std::unordered_map<Use, Count>& counts, const Counts& more) {
    for (const auto& use : more) {
        Count& n = counts[use.first];
        n = add_counts(n, use.second);
    }
}

} // namespace

CountReader::~CountReader() = default;
bool CountReader::reads_values() const { return false; }
void CountReader::enter(const ElementLine*, const SubcktDef*, CountWalk&) {}
void CountReader::leave(const ElementLine*, CountWalk&) {}
void CountReader::element(const ElementLine&, CountWalk&) {}
void CountReader::subckt_line(const ElementLine&, const SubcktDef*, CountWalk&) {}
void CountReader::instance(const ElementLine&, const SubcktDef&, const ParamScope*, CountWalk&) {}
void CountReader::problem(const ElementLine*, string_view, const SelectError&, CountWalk&) {}

CountWalk::CountWalk(const Netlist& netlist, CountReader& reader)
    : HierarchyWalk(netlist), reader_(reader), memo_(reentrant_subckts(netlist.top)),
      lists_(false),
      reads_(netlist.top, top().scope.parhier(), selector(), lists_, reader.reads_values()) {}

CountWalk::~CountWalk() = default;

void CountWalk::run(const SubcktDef* root, Counts& counts) {
    counts.clear();
    counts_ = &counts;
    open_.clear();
    prefix_.clear();
    deepest_ = 0;
    HierarchyWalk::run(root);
}

bool CountWalk::follows(const ElementLine& line, const SubcktDef& def, const ParamScope* child) {
    reader_.instance(line, def, child, *this);
    Open instance;
    instance.def = &def;
    instance.level = path().size() - 1;
    auto height = heights_.find(&def);
    if (height != heights_.end()) instance.height = height->second;
    instance.kept = memo_.keeps(&def);
    if (instance.kept) {
        instance.key = key_of(line, child, instance);
        if (Kept kept = memo_.find(&def, instance.key.bytes)) {
            add(open_.back().counts, *kept);
            deepest_ = std::max(deepest_, instance.level + instance.height);
            return false;
        }
    }
    next_ = std::move(instance);
    return true;
}

// What the counts of `instance` depend on (see the top). `child` holds the
// parameters that `line` passes; null when it passes nothing.
MemoKey CountWalk::key_of(const ElementLine& line, const ParamScope* child, const Open& instance) {
    const Open& here = open_.back();
    const Reads* reads = reads_.reads_on_path(*instance.def, path(), here.list);
    bool far = instance.level + instance.height > kHspiceReadReach;
    MemoKey key;
    key.bytes.reserve(kUsualKeySize);
    key.add(reads != nullptr ? kReadsKey : kContextKey);
    key.add(reinterpret_cast<std::uintptr_t>(instance.def));
    if (reads != nullptr) {
        key.add(reinterpret_cast<std::uintptr_t>(reads));
    } else {
        key.add(here.context);
    }
    key.add(far ? instance.level : kNoLevel);
    bool in_conditions = reads == nullptr || reads->in_conditions;
    EvalResult bound;
    auto add_binding = [&](const ParamScope& level, const std::string& name, bool in_condition) {
        if (level.binding(name, in_condition, bound)) {
            key.add(bound);
        } else {
            key.add_unbound();
        }
    };
    for (const KeyValue& kv : line.subckt_call().params) {
        // The `m` of the line multiplies the instance: the subckt does not
        // see it.
        std::string name = ascii_lower(line.text(kv.key));
        if (name == "m" || (reads != nullptr && reads->all.count(name) == 0)) continue;
        key.add(name);
        key.add(child->get(name));
        if (in_conditions) add_binding(*child, name, true);
    }
    if (reads == nullptr) return key;
    key.add(string_view()); // the end of the values passed
    for (const std::string& name : reads->outside) {
        add_binding(scope(), name, false);
        if (in_conditions) add_binding(scope(), name, true);
    }
    return key;
}

void CountWalk::subckt_line(const ElementLine& line, const SubcktDef* def) {
    subckt_line_ = &line;
    asked_at_line_ = order().asked();
    reader_.subckt_line(line, def, *this);
}

void CountWalk::enter(const ElementLine* line, const SubcktDef* def) {
    Open level;
    if (line != nullptr) {
        const Open& above = open_.back();
        level = std::move(next_);
        level.asked = asked_at_line_;
        bool own = has_own_context(line->subckt_call(), *def);
        level.context = own ? next_context_++ : above.context;
        level.list = lists_.with_branches(above.list, def->body, *path().back().branches);
        level.deepest_before = deepest_;
        deepest_ = level.level + 1;
        prefix_.append(line->text(line->subckt_call().name)).push_back('.');
    } else if (def != nullptr) {
        // Where the walk starts, below the top level and the text parents.
        level.def = def;
        level.context = next_context_++;
        for (std::size_t k = 1; k < path().size(); ++k) {
            level.list = lists_.with_branches(level.list, *path()[k].level, *path()[k].branches);
        }
    }
    open_.push_back(std::move(level));
    reader_.enter(line, def, *this);
}

void CountWalk::leave(const ElementLine* line) {
    reader_.leave(line, *this);
    Open level = std::move(open_.back());
    open_.pop_back();
    Counts counts(level.counts.begin(), level.counts.end());
    if (line == nullptr) {
        *counts_ = std::move(counts);
        return;
    }
    string_view name = line->text(line->subckt_call().name);
    prefix_.resize(prefix_.size() - name.size() - 1);
    if (deepest_ - level.level > level.height) heights_[level.def] = deepest_ - level.level;
    deepest_ = std::max(deepest_, level.deepest_before);
    add(open_.back().counts, counts);
    if (level.kept && order().asked() == level.asked) {
        memo_.keep(level.def, std::move(level.key.bytes),
                   std::make_shared<const Counts>(std::move(counts)));
    }
}

void CountWalk::element(const ElementLine& line) { reader_.element(line, *this); }

void CountWalk::problem(string_view name, string_view, SelectError error) {
    const ElementLine* line = error.kind == SelectError::Kind::Condition ? nullptr : subckt_line_;
    reader_.problem(line, name, error, *this);
}

} // namespace spice
