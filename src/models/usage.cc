// How many MOSFETs use each model, counted down the instance hierarchy with
// a memo: an instance whose key was met before adds the counts kept for it.
//
// Two instances with one key have the same counts. The counts of an
// instance of `D`, made by the line `x`, depend only on:
//  (1) `D`;
//  (2) the definitions that the lines in and below it find for model and
//      subckt names: those on the instance path, with their active branches;
//  (3) the value of each expression evaluated in or below it (a MOSFET size,
//      a value passed, an `.if` condition, a bin limit);
//  (4) the subckts open above it (Recursive) and its depth (TooDeep).
// An error counts by its message; its path (the first MOSFET's) is no count.
// The key covers each:
//  (1) Both kinds of key hold the address of `D`.
//  (4) The instances of a definition that a path can re-enter
//      (usage/reentrant.h) are never kept, so below a kept one no open subckt
//      comes again. A key holds the level of `x` when that level plus the
//      height seen for `D` passes kHspiceReadReach. Reading an instance
//      raises that height to its whole subtree, so a key without a level
//      finds only counts whose subtree stays within kHspiceReadReach of the
//      top: far from kMaxHierarchyDepth, and with no far read (each far read
//      is evaluated, so that `far_reads` is complete).
//  (2, 3) A `reads` key: usage/reads.h finds, without evaluating, the names
//      that the contents of `D` read at its level or above (`Reads::all`),
//      and those that come from above it (`Reads::outside`). The key holds
//      the list of definitions seen (`Lists`), the value of each passed value
//      that is read, and the binding seen from `x` of each outside name. A
//      condition compares exactly, so a parameter can have another value
//      there: where a condition reads, the key holds that value too. The
//      `.param` statements and defaults of `D` are its own texts, evaluated
//      from these, so every expression below has one value. When the reads
//      cannot be known (`ReadFinder::reads_on_path` gives null), the key is
//      a `context` key.
//  (2, 3) A `context` key holds every value passed on `x`, as a value and as
//      a condition reads it, and the context of the level of `x`. An instance
//      that can change anything below it (`has_own_context`) gets a new
//      context, any other keeps the one above. So two levels with one context
//      are under one instance and see the same definitions and parameters.
// The memo forgets entries (seldom repeated, or all when too big): it then
// misses more and counts the same.
#include <algorithm>
#include <unordered_map>
#include <utility>

#include "hier/walk.h"
#include "models/mos_line.h"
#include "models/usage/memo.h"
#include "models/usage/reads.h"
#include "models/usage/reentrant.h"
#include "spice/models.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

constexpr std::uint64_t kReadsKey = 0;
constexpr std::uint64_t kContextKey = 1;
constexpr std::uint64_t kNoLevel = ~std::uint64_t{0};
constexpr std::size_t kUsualKeySize = 96; // bytes: one allocation for most keys

class UsageWalk : public HierarchyWalk {
  public:
    explicit UsageWalk(const Netlist& netlist)
        : HierarchyWalk(netlist),
          memo_(reentrant_subckts(netlist.top)),
          reads_(netlist.top, top().scope.parhier(), selector(), lists_) {}

    // Once it has run.
    void result(ModelUsage& usage) const;

  protected:
    bool follows(const ElementLine& line, const SubcktDef& def,
                 const ParamScope* child) override;
    void enter(const ElementLine* line, const SubcktDef* def) override;
    void element(const ElementLine& line) override;
    void leave(const ElementLine* line) override;
    void problem(string_view name, string_view word, SelectError error) override;

  private:
    // What a MOSFET uses: a model, or the error that left it without one.
    struct Use {
        const Item<Model>* model = nullptr; // null: an error
        SelectError error;
        std::string path; // of the first line that had the error
    };

    // A level that the walk is reading.
    struct Open {
        // The MOSFETs of the level and below, by use.
        std::unordered_map<std::uint32_t, std::uint64_t> counts;
        Context context = kTopContext;
        ListNumber list = kTopList;

        // For the instance that an X line makes:
        const SubcktDef* def = nullptr;
        std::size_t level = 0;          // of the line: the subckts above it
        std::size_t height = 0;         // the most levels an instance of `def` held so far
        std::size_t deepest_before = 0; // `deepest_` when the walk went in
        bool kept = false;              // its counts go to the memo, under `key`
        MemoKey key;
    };

    MemoKey key_of(const ElementLine& line, const ParamScope* child, const Open& instance);
    void count(std::uint32_t use) { open_.back().counts[use] += 1; }
    std::uint32_t error_use(SelectError error, string_view name);

    std::vector<Use> uses_; // in the order met
    std::unordered_map<const Item<Model>*, std::uint32_t> model_uses_;
    std::unordered_map<std::string, std::uint32_t> error_uses_; // by message
    std::vector<Open> open_; // the levels being read, the top one first
    Open next_;              // the instance that `follows` let the walk enter
    Counts total_;
    std::string prefix_; // the instances above a line: `Xa.Xb.`

    Memo memo_;
    Lists lists_;
    ReadFinder reads_;
    Context next_context_ = kFirstNewContext;
    // The most levels an instance of each definition holds: its own and
    // those below it (see (4) at the top).
    std::unordered_map<const SubcktDef*, std::size_t> heights_;
    std::size_t deepest_ = 0; // the deepest level reached below the open instance
};

void add(std::unordered_map<std::uint32_t, std::uint64_t>& counts, const Counts& more) {
    for (const auto& use : more) counts[use.first] += use.second;
}

bool UsageWalk::follows(const ElementLine& line, const SubcktDef& def,
                        const ParamScope* child) {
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
MemoKey UsageWalk::key_of(const ElementLine& line, const ParamScope* child,
                          const Open& instance) {
    const Open& here = open_.back();
    const Reads* reads = reads_.reads_on_path(*instance.def, path(), here.list);
    bool far = instance.level + instance.height > kHspiceReadReach;
    MemoKey key;
    key.bytes.reserve(kUsualKeySize);
    key.add(reads != nullptr ? kReadsKey : kContextKey);
    key.add(reinterpret_cast<std::uintptr_t>(instance.def));
    key.add(reads != nullptr ? here.list : here.context);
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

void UsageWalk::enter(const ElementLine* line, const SubcktDef* def) {
    Open level;
    if (line != nullptr) {
        const Open& above = open_.back();
        level = std::move(next_);
        bool own = has_own_context(line->subckt_call(), *def);
        level.context = own ? next_context_++ : above.context;
        level.list = lists_.with_branches(above.list, def->body, *path().back().branches);
        level.deepest_before = deepest_;
        deepest_ = level.level + 1;
        prefix_.append(line->text(line->subckt_call().name)).push_back('.');
    } else if (def != nullptr) {
        level.context = kStartContext;
        level.list = lists_.with_branches(kTopList, def->body, *path().back().branches);
    }
    open_.push_back(std::move(level));
}

void UsageWalk::leave(const ElementLine* line) {
    Open level = std::move(open_.back());
    open_.pop_back();
    Counts counts(level.counts.begin(), level.counts.end());
    if (line == nullptr) {
        total_ = std::move(counts);
        return;
    }
    string_view name = line->text(line->subckt_call().name);
    prefix_.resize(prefix_.size() - name.size() - 1);
    if (deepest_ - level.level > level.height) heights_[level.def] = deepest_ - level.level;
    deepest_ = std::max(deepest_, level.deepest_before);
    add(open_.back().counts, counts);
    if (level.kept) {
        memo_.keep(level.def, std::move(level.key.bytes),
                   std::make_shared<const Counts>(std::move(counts)));
    }
}

void UsageWalk::element(const ElementLine& line) {
    if (line.kind() != RecordKind::Mosfet) return;
    MosLine mos = selector().read(line, path());
    Selection selection;
    SelectError error;
    if (!selector().select(mos, path(), selection, error)) {
        count(error_use(std::move(error), line.text(line.mosfet().name)));
        return;
    }
    auto known = model_uses_.emplace(selection.model, static_cast<std::uint32_t>(uses_.size()));
    if (known.second) uses_.push_back(Use{selection.model, {}, {}});
    count(known.first->second);
}

void UsageWalk::problem(string_view name, string_view, SelectError error) {
    count(error_use(std::move(error), name));
}

// Two errors with one message are one use: two sizes that print the same
// are one row of the list.
std::uint32_t UsageWalk::error_use(SelectError error, string_view name) {
    auto known = error_uses_.emplace(error.message(), static_cast<std::uint32_t>(uses_.size()));
    if (known.second) uses_.push_back(Use{nullptr, std::move(error), prefix_ + std::string(name)});
    return known.first->second;
}

void UsageWalk::result(ModelUsage& usage) const {
    std::vector<std::uint64_t> counts(uses_.size(), 0);
    for (const auto& use : total_) counts[use.first] = use.second;
    // In the order met, which is that of the list: the stable sorts keep it
    // for two models of one name and one count.
    for (std::size_t k = 0; k < uses_.size(); ++k) {
        const Use& use = uses_[k];
        if (use.model != nullptr) {
            usage.models.push_back(ModelUsage::Use{use.model, counts[k]});
        } else {
            usage.errors.push_back(ModelUsage::Failure{use.error, counts[k], use.path});
        }
        if (use.model != nullptr || use.error.is_mosfet()) usage.mosfets += counts[k];
    }
    std::stable_sort(usage.models.begin(), usage.models.end(),
                     [](const ModelUsage::Use& a, const ModelUsage::Use& b) {
                         if (a.mosfets != b.mosfets) return a.mosfets > b.mosfets;
                         return a.model->text((*a.model)->name) < b.model->text((*b.model)->name);
                     });
    std::stable_sort(usage.errors.begin(), usage.errors.end(),
                     [](const ModelUsage::Failure& a, const ModelUsage::Failure& b) {
                         if (a.count != b.count) return a.count > b.count;
                         if (a.path != b.path) return a.path < b.path;
                         return a.error.message() < b.error.message();
                     });
    usage.far_reads = far_reads();
}

} // namespace

bool model_usage(const Netlist& netlist, std::string_view subckt, ModelUsage& usage) {
    usage = ModelUsage();
    UsageWalk walk(netlist);
    if (!walk.run(subckt)) return false;
    walk.result(usage);
    return true;
}

} // namespace spice
