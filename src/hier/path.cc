// The search of a path: the instances whose full names start it, in the
// order HSPICE creates them, and the element that it names.
#include "hier/path.h"

#include <algorithm>
#include <map>
#include <tuple>
#include <unordered_set>

#include "dspf/files.h"
#include "hier/roots.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::size_t;
using std::string_view;

constexpr size_t kNone = ~size_t{0};

constexpr std::uint64_t kHashStart = 0xcbf29ce484222325;

// FNV-1a of `name` in lower case, continued from `hash`
std::uint64_t name_hash(string_view name, std::uint64_t hash = kHashStart) {
    for (char c : name) hash = (hash ^ static_cast<unsigned char>(ascii_lower(c))) * 0x100000001b3;
    return hash;
}

// An element of an instance whose name starts the rest of the path.
struct Candidate {
    const ElementLine* line = nullptr;
    size_t length = 0; // of its name
};

// An element that the whole path names.
struct Found {
    size_t inst = kNone;
    const ElementLine* line = nullptr;

    bool is_set() const { return inst != kNone; }
};

// Where a path can leave the instances for the names that a DSPF flattens:
// `at` the instance path before a `.`, the deepest first, then the root
struct Cut {
    string_view at;
    size_t rest_at = 0;
};

std::vector<Cut> cuts_of(string_view full) {
    std::vector<Cut> cuts;
    for (size_t dot = full.rfind('.'); dot != string_view::npos && dot > 0;
         dot = full.rfind('.', dot - 1)) {
        cuts.push_back(Cut{full.substr(0, dot), dot + 1});
    }
    cuts.push_back(Cut{});
    return cuts;
}

// Splits `rest` at each `.`; false when a name is empty
bool names_after(string_view rest, std::vector<string_view>& names) {
    names.clear();
    for (size_t start = 0; start <= rest.size();) {
        size_t dot = std::min(rest.find('.', start), rest.size());
        if (dot == start) return false;
        names.push_back(rest.substr(start, dot - start));
        start = dot + 1;
    }
    return true;
}

std::string joined(const std::vector<string_view>& names, size_t count, string_view divider) {
    std::string text;
    for (size_t k = 0; k < count; ++k) {
        if (k > 0) text += divider;
        text += names[k];
    }
    return text;
}

// A device below X instances is written with its element letter in front
// (`MXB0/XI0/MN1` for `MN1` of `XB0/XI0`). Empty when the last name is empty.
std::string with_element_letter(string_view names, string_view divider) {
    size_t cut = names.rfind(divider);
    string_view last = cut == string_view::npos ? names : names.substr(cut + divider.size());
    if (last.empty()) return {};
    return std::string(last.substr(0, first_char(last).len)) + std::string(names);
}

template <class Wanted> Found first_where(const std::vector<Found>& items, Wanted wanted) {
    for (const Found& f : items) {
        if (wanted(f)) return f;
    }
    return {};
}

} // namespace

// An instance whose full name is the path up to `pos`, without the `.` there.
// It stands for every instance with its place, definition, lookup context,
// open cyclic definitions and lookup scope: these have the same instances
// below them, and it is the one that HSPICE creates first.
struct PathInstance {
    const SubcktDef* def = nullptr; // null: the top level
    const ElementLine* line = nullptr;
    size_t pos = 0;
    size_t parent = kNone;
    std::unique_ptr<LevelScope> scope; // null: the top level
    std::uint32_t unit = 0;    // its own lookup scope (PathSearch::units_)
    std::uint32_t context = 0; // the lookup scopes above it (PathSearch::contexts_)
    std::uint32_t open = 0;    // the cyclic definitions it is in (PathSearch::opens_)
};

class PathSearch {
  public:
    PathSearch(PathFinder& finder, const SubcktDef* root, string_view full);

    // Makes the instances in creation order. False past the budget of the
    // definitions (PathFinder::DefFacts).
    bool expand(PathError& error);
    bool pick(PathWant want, FoundPath& found, PathError& error);
    // The path names the root.
    void root_path(FoundPath& found) { levels_to(0, found); }

  private:
    // A level where a lookup of a definition name looks: its definitions
    // and those of its active branches, the last branch first.
    struct LookupScope {
        const Level* level = nullptr;
        std::vector<const Level*> branches;
    };
    // What makes instances alike (PathInstance)
    struct Kept {
        size_t pos = 0;
        const SubcktDef* def = nullptr;
        std::uint32_t context = 0;
        std::uint32_t open = 0;
        std::uint32_t unit = 0;

        bool operator<(const Kept& o) const {
            return std::tie(pos, def, context, open, unit) <
                   std::tie(o.pos, o.def, o.context, o.open, o.unit);
        }
    };
    // `by` makes an instance that `kept` stands for
    struct Made {
        size_t kept = 0;
        size_t by = 0;
    };

    const ParamScope& scope_of(size_t k) const {
        const PathInstance& it = insts_[k];
        return it.scope != nullptr ? it.scope->scope : finder_.top_.scope;
    }
    PathLevel level_of(size_t k) const;
    std::vector<size_t> chain(size_t k) const;
    std::vector<Candidate> candidates(size_t k);
    std::vector<const ElementLine*> lines_of(size_t k) const;
    std::uint32_t unit_id(const Level& level, const std::vector<const Level*>& branches);
    std::uint32_t context_id(const std::vector<std::uint32_t>& units);
    std::uint32_t context_below(size_t k);
    const SubcktDef* bind(size_t k, string_view name) const;
    bool follows(size_t k, const SubcktCall& x, const SubcktDef* def, SelectError& error) const;
    bool make(size_t k, const ElementLine& line, size_t pos, const SubcktDef* def,
              std::uint32_t context, PathError& error);
    void count();
    size_t element_place() const;
    void levels_to(size_t k, FoundPath& found);
    void found_path(Found end, PathPick pick, FoundPath& found);
    bool hidden(Found f, PathError& error) const;
    bool no_element(PathError& error);

    PathFinder& finder_;
    const PathFinder::DefFacts& defs_;
    string_view full_;
    // The levels above the first instance: the text parents of the root (the
    // top level is not here) and the root, which is `insts_[0]`.
    std::vector<const SubcktDef*> root_defs_;
    std::vector<std::unique_ptr<LevelScope>> root_scopes_;
    std::vector<PathInstance> insts_; // in creation order
    std::vector<size_t> first_;       // by place in the path: the first instance there
    std::vector<Found> found_x_;      // in creation order
    std::vector<Found> found_dev_;
    std::map<Kept, size_t> kept_;
    std::vector<Made> made_;
    // By instance: how many instances it stands for; by place: how many
    // instances have that full name
    std::vector<std::uint64_t> stands_for_;
    std::vector<std::uint64_t> sharing_;

    std::vector<LookupScope> units_;
    std::map<std::pair<const Level*, std::vector<const Level*>>, std::uint32_t> unit_ids_;
    std::uint32_t top_unit_ = 0;
    // Lookup contexts: the scopes above an instance where a lookup can stop,
    // nearest first (0: none); and the cells of all of them
    std::vector<std::vector<std::uint32_t>> contexts_;
    std::map<std::vector<std::uint32_t>, std::uint32_t> context_ids_;
    size_t cells_ = 0;
    // Sets of cyclic definitions, sorted (0: none)
    std::vector<std::vector<const SubcktDef*>> opens_;
    std::map<std::vector<const SubcktDef*>, std::uint32_t> open_ids_;
};

PathSearch::PathSearch(PathFinder& finder, const SubcktDef* root, string_view full)
    : finder_(finder), defs_(finder.defs()), full_(full), first_(full.size() + 2, kNone),
      contexts_(1), opens_(1) {
    const TopLevel& top = finder_.top_;
    top_unit_ = unit_id(finder_.netlist_.top, top.active.branches);
    if (root != nullptr) {
        root_defs_ = text_parents(*root);
        root_defs_.push_back(root);
    }
    const ParamScope* above = &top.scope;
    for (const SubcktDef* def : root_defs_) {
        ActiveBranches active;
        ParamScope scope = instance_scope(*above, *def, nullptr, active);
        root_scopes_.push_back(
            std::unique_ptr<LevelScope>(new LevelScope{std::move(scope), std::move(active)}));
        above = &root_scopes_.back()->scope;
    }
    PathInstance start;
    start.def = root;
    start.unit = top_unit_;
    if (root != nullptr) {
        start.scope = std::move(root_scopes_.back());
        root_scopes_.pop_back();
        start.unit = unit_id(root->body, start.scope->active.branches);
        // The text parents, nearest first (golden/NOTES.md, "Choices not probed")
        if (defs_.hot.count(root) != 0) {
            std::vector<std::uint32_t> parents;
            for (size_t p = root_scopes_.size(); p-- > 0;) {
                parents.push_back(
                    unit_id(root_defs_[p]->body, root_scopes_[p]->active.branches));
            }
            start.context = context_id(parents);
        }
        std::vector<const SubcktDef*> open;
        for (const SubcktDef* def : root_defs_) {
            if (defs_.cyclic.count(def) != 0) open.push_back(def);
        }
        std::sort(open.begin(), open.end());
        if (!open.empty()) {
            start.open = static_cast<std::uint32_t>(opens_.size());
            open_ids_.emplace(open, start.open);
            opens_.push_back(std::move(open));
        }
    }
    insts_.push_back(std::move(start));
    first_[0] = 0;
}

PathLevel PathSearch::level_of(size_t k) const {
    const PathInstance& it = insts_[k];
    if (it.scope == nullptr) {
        return PathLevel{&finder_.top_.scope, &finder_.netlist_.top, &finder_.top_.active.branches};
    }
    return PathLevel{&it.scope->scope, &it.def->body, &it.scope->active.branches};
}

// The instances from the root to `k`.
std::vector<size_t> PathSearch::chain(size_t k) const {
    std::vector<size_t> chain;
    for (; k != kNone; k = insts_[k].parent) chain.push_back(k);
    std::reverse(chain.begin(), chain.end());
    return chain;
}

// The lines of the instance `k`: those of its level and its active branches.
std::vector<const ElementLine*> PathSearch::lines_of(size_t k) const {
    PathLevel level = level_of(k);
    return in_order(*level.level, *level.branches, &Level::elements, &BlockPlace::elements);
}

// In line order; of a name written twice, the first line.
std::vector<Candidate> PathSearch::candidates(size_t k) {
    string_view rest = full_.substr(insts_[k].pos);
    std::vector<Candidate> found;
    const Level& level = *level_of(k).level;
    if (!level.blocks.empty()) {
        for (const ElementLine* line : lines_of(k)) {
            string_view name = line->name();
            if (name.size() > rest.size() ||
                !equals_ignore_case(rest.substr(0, name.size()), name)) {
                continue;
            }
            if (name.size() < rest.size() && rest[name.size()] != '.') continue;
            auto same = [&](const Candidate& c) { return c.length == name.size(); };
            if (std::none_of(found.begin(), found.end(), same)) {
                found.push_back(Candidate{line, name.size()});
            }
        }
        return found;
    }
    const PathFinder::NameIndex& index = finder_.names_of(level);
    const auto& names = index.names;
    std::vector<std::pair<std::uint32_t, size_t>> hits; // (index, length)
    // The names that start `rest` and end at a `.` or at its end, no longer
    // than the longest name of the level; the hash goes on from the last one.
    std::uint64_t hash = kHashStart;
    size_t hashed = 0;
    for (size_t end = rest.find('.');; end = rest.find('.', end + 1)) {
        string_view name = rest.substr(0, end);
        if (name.size() > index.longest) break;
        hash = name_hash(name.substr(hashed), hash);
        hashed = name.size();
        auto at = std::lower_bound(names.begin(), names.end(), std::make_pair(hash, 0u));
        for (; at != names.end() && at->first == hash; ++at) {
            if (equals_ignore_case(level.elements[at->second].name(), name)) {
                hits.emplace_back(at->second, name.size());
                break;
            }
        }
        if (end == string_view::npos) break;
    }
    std::sort(hits.begin(), hits.end());
    for (const auto& hit : hits) found.push_back(Candidate{&level.elements[hit.first], hit.second});
    return found;
}

std::uint32_t PathSearch::unit_id(const Level& level, const std::vector<const Level*>& branches) {
    auto key = std::make_pair(&level, branches);
    auto known = unit_ids_.find(key);
    if (known != unit_ids_.end()) return known->second;
    const auto id = static_cast<std::uint32_t>(units_.size());
    units_.push_back(LookupScope{&level, branches});
    unit_ids_.emplace(std::move(key), id);
    return id;
}

// The scopes of `units` (nearest first) where a lookup can stop: a scope
// is kept when it is the nearest one for a name that it defines, so a
// context is at most as long as the number of nested names.
std::uint32_t PathSearch::context_id(const std::vector<std::uint32_t>& units) {
    std::unordered_set<std::string> covered;
    std::vector<std::uint32_t> context;
    for (std::uint32_t id : units) {
        const LookupScope& unit = units_[id];
        bool nearest = false;
        auto add = [&](const Level& level) {
            for (const auto& named : level.subckt_index) {
                if (covered.insert(named.first).second) nearest = true;
            }
        };
        for (const Level* branch : unit.branches) add(*branch);
        add(*unit.level);
        if (nearest) context.push_back(id);
    }
    if (context.empty()) return 0;
    auto known = context_ids_.find(context);
    if (known != context_ids_.end()) return known->second;
    const auto id = static_cast<std::uint32_t>(contexts_.size());
    cells_ += context.size();
    contexts_.push_back(context);
    context_ids_.emplace(std::move(context), id);
    return id;
}

// The lookup context of the instances that `k` makes
std::uint32_t PathSearch::context_below(size_t k) {
    const PathInstance& it = insts_[k];
    if (it.def == nullptr) return 0; // the top level, where every lookup ends
    std::vector<std::uint32_t> units{it.unit};
    const std::vector<std::uint32_t>& above = contexts_[it.context];
    units.insert(units.end(), above.begin(), above.end());
    return context_id(units);
}

// The definition that `name` gives in the instance `k`: the nearest one up
// its lookup scopes, else the top level's. A definition that is not hot
// calls no name defined below the top level.
const SubcktDef* PathSearch::bind(size_t k, string_view name) const {
    const std::string key = subckt_key(name);
    auto look = [&](std::uint32_t id) -> const SubcktDef* {
        const LookupScope& unit = units_[id];
        for (size_t b = unit.branches.size(); b-- > 0;) {
            if (const SubcktDef* def = unit.branches[b]->find_subckt_key(key)) return def;
        }
        return unit.level->find_subckt_key(key);
    };
    const PathInstance& it = insts_[k];
    if (it.def != nullptr && defs_.hot.count(it.def) != 0) {
        if (const SubcktDef* def = look(it.unit)) return def;
        for (std::uint32_t id : contexts_[it.context]) {
            if (const SubcktDef* def = look(id)) return def;
        }
    }
    return look(top_unit_);
}

// As can_follow, with no limit of depth: a written path is followed to its
// end. A definition open above `k` is one of its cyclic ones.
bool PathSearch::follows(size_t k, const SubcktCall& x, const SubcktDef* def,
                         SelectError& error) const {
    if (def == nullptr) {
        error.kind = SelectError::Kind::NoSubckt;
    } else if (x.nodes.size() != def->def->ports.size()) {
        error.kind = SelectError::Kind::NodeCount;
        error.ports = def->def->ports.size();
        error.count = x.nodes.size();
    } else if (defs_.cyclic.count(def) != 0 &&
               std::binary_search(opens_[insts_[k].open].begin(), opens_[insts_[k].open].end(),
                                  def)) {
        error.kind = SelectError::Kind::Recursive;
    } else {
        return true;
    }
    return false;
}

// At each instance, an element whose name continues the path either ends it
// (found) or is an X line that makes the next instance.
bool PathSearch::expand(PathError& error) {
    for (size_t k = 0; k < insts_.size(); ++k) {
        bool has_below = false; // `below` is the context of the instances `k` makes
        std::uint32_t below = 0;
        for (const Candidate& c : candidates(k)) {
            size_t end = insts_[k].pos + c.length;
            bool is_x = c.line->kind() == RecordKind::SubcktCall;
            if (end == full_.size()) {
                (is_x ? found_x_ : found_dev_).push_back(Found{k, c.line});
                continue;
            }
            if (!is_x) continue;
            const SubcktCall& x = c.line->subckt_call();
            const SubcktDef* def = bind(k, c.line->text(x.subckt));
            SelectError not_followed;
            if (!follows(k, x, def, not_followed)) continue;
            std::uint32_t context = 0;
            if (defs_.hot.count(def) != 0) {
                if (!has_below) {
                    below = context_below(k);
                    has_below = true;
                }
                context = below;
            }
            if (!make(k, *c.line, end + 1, def, context, error)) return false;
        }
    }
    count();
    return true;
}

// The instance kept for the one that `line` of `k` makes; a new one when
// none stands for it yet
bool PathSearch::make(size_t k, const ElementLine& line, size_t pos, const SubcktDef* def,
                      std::uint32_t context, PathError& error) {
    std::unique_ptr<LevelScope> scope;
    auto make_scope = [&] {
        ActiveBranches active;
        ParamScope made = instance_scope(scope_of(k), *def, &line, active);
        scope.reset(new LevelScope{std::move(made), std::move(active)});
    };
    // The active branches of the body depend on the instance's parameters
    const bool branched = !def->body.blocks.empty();
    if (branched) make_scope();
    static const std::vector<const Level*> kNoBranches;
    Kept key;
    key.pos = pos;
    key.def = def;
    key.context = context;
    key.open = insts_[k].open;
    key.unit = unit_id(def->body, branched ? scope->active.branches : kNoBranches);
    if (defs_.cyclic.count(def) != 0) {
        std::vector<const SubcktDef*> open = opens_[key.open];
        open.insert(std::lower_bound(open.begin(), open.end(), def), def);
        auto known = open_ids_.find(open);
        if (known == open_ids_.end()) {
            known = open_ids_.emplace(open, static_cast<std::uint32_t>(opens_.size())).first;
            opens_.push_back(std::move(open));
        }
        key.open = known->second;
    }
    auto kept = kept_.find(key);
    if (kept != kept_.end()) {
        made_.push_back(Made{kept->second, k});
        return true;
    }
    if (insts_.size() + cells_ >= defs_.budget) {
        error = PathError{};
        error.kind = PathError::Kind::TooManyReadings;
        error.budget = defs_.budget;
        return false;
    }
    if (!branched) make_scope();
    PathInstance made;
    made.def = def;
    made.line = &line;
    made.pos = pos;
    made.parent = k;
    made.scope = std::move(scope);
    made.unit = key.unit;
    made.context = context;
    made.open = key.open;
    if (first_[pos] == kNone) first_[pos] = insts_.size();
    made_.push_back(Made{insts_.size(), k});
    kept_.emplace(key, insts_.size());
    insts_.push_back(std::move(made));
    return true;
}

// How many instances each kept one stands for, and how many have each full
// name: a maker is at a lower place than what it makes.
void PathSearch::count() {
    std::stable_sort(made_.begin(), made_.end(), [&](const Made& a, const Made& b) {
        return insts_[a.kept].pos < insts_[b.kept].pos;
    });
    auto add = [](std::uint64_t a, std::uint64_t b) {
        return a > UINT64_MAX - b ? UINT64_MAX : a + b;
    };
    stands_for_.assign(insts_.size(), 0);
    stands_for_[0] = 1;
    for (const Made& m : made_) stands_for_[m.kept] = add(stands_for_[m.kept], stands_for_[m.by]);
    sharing_.assign(full_.size() + 2, 0);
    for (size_t k = 0; k < insts_.size(); ++k) {
        sharing_[insts_[k].pos] = add(sharing_[insts_[k].pos], stands_for_[k]);
    }
}

// After the last `.` of the path (0 when none).
size_t PathSearch::element_place() const {
    size_t dot = full_.rfind('.');
    return dot == string_view::npos ? 0 : dot + 1;
}

bool PathSearch::pick(PathWant want, FoundPath& found, PathError& error) {
    size_t owner = first_[element_place()];
    Found device = first_where(found_dev_, [&](const Found& f) { return f.inst == owner; });
    Found x = found_x_.empty() ? Found{} : found_x_.front();
    if (device.is_set() && (want == PathWant::Element || !x.is_set())) {
        found_path(device, PathPick::ElementRule, found);
        return true;
    }
    if (x.is_set()) {
        found_path(x, PathPick::InstanceRule, found);
        return true;
    }
    // A device that only a later instance with the full name before the
    // last `.` holds; else a device in the first instance with its own full
    // name.
    size_t place = element_place();
    Found later =
        first_where(found_dev_, [&](const Found& f) { return insts_[f.inst].pos == place; });
    Found own = first_where(found_dev_,
                            [&](const Found& f) { return first_[insts_[f.inst].pos] == f.inst; });
    if (later.is_set()) return hidden(later, error);
    if (own.is_set()) {
        found_path(own, PathPick::DottedName, found);
        found.has_owner = owner != kNone;
        return true;
    }
    return found_dev_.empty() ? no_element(error) : hidden(found_dev_.front(), error);
}

// The levels from the top to the instance `k`.
void PathSearch::levels_to(size_t k, FoundPath& found) {
    found = FoundPath{};
    const TopLevel& top = finder_.top_;
    found.levels.push_back(PathLevel{&top.scope, &finder_.netlist_.top, &top.active.branches});
    found.steps.emplace_back();
    for (size_t p = 0; p < root_scopes_.size(); ++p) {
        const LevelScope& level = *root_scopes_[p];
        found.levels.push_back(
            PathLevel{&level.scope, &root_defs_[p]->body, &level.active.branches});
        found.steps.push_back(PathStep{nullptr, root_defs_[p], 0, 1});
    }
    for (std::unique_ptr<LevelScope>& scope : root_scopes_)
        found.scopes.push_back(std::move(scope));
    for (size_t at : chain(k)) {
        PathInstance& it = insts_[at];
        if (it.scope == nullptr) continue; // the top level
        found.levels.push_back(level_of(at));
        size_t name_length = at == 0 ? 0 : it.pos - 1;
        size_t sharing = at == 0 ? 1 : static_cast<size_t>(sharing_[it.pos]);
        found.steps.push_back(PathStep{it.line, it.def, name_length, sharing});
        found.scopes.push_back(std::move(it.scope));
    }
    found.root_levels = 1 + root_defs_.size();
    found.path = ascii_lower(full_);
}

void PathSearch::found_path(Found end, PathPick pick, FoundPath& found) {
    levels_to(end.inst, found);
    found.element = end.line;
    found.pick = pick;
    found.named = found_x_.size() + found_dev_.size();
    if (end.line->kind() != RecordKind::SubcktCall) return;
    const SubcktCall& x = end.line->subckt_call();
    found.binds_to = find_subckt(found.levels, end.line->text(x.subckt));
    std::vector<const SubcktDef*> expanding;
    for (size_t p = 1; p < found.steps.size(); ++p) expanding.push_back(found.steps[p].def);
    // (a written path is followed to its end: no limit of depth)
    if (!can_follow(x, found.binds_to, expanding, found.not_followed) &&
        found.not_followed.kind != SelectError::Kind::TooDeep) {
        found.not_followed.name.assign(found.binds_to != nullptr ? found.binds_to->name()
                                                                 : end.line->text(x.subckt));
        return;
    }
    ActiveBranches active;
    ParamScope scope =
        instance_scope(*found.levels.back().scope, *found.binds_to, end.line, active);
    found.scopes.push_back(
        std::unique_ptr<LevelScope>(new LevelScope{std::move(scope), std::move(active)}));
    const LevelScope& made = *found.scopes.back();
    found.levels.push_back(PathLevel{&made.scope, &found.binds_to->body, &made.active.branches});
    std::uint64_t named = 0; // the instances that the X lines at the end make
    for (const Found& f : found_x_) named += stands_for_[f.inst];
    found.not_followed = SelectError{};
    found.steps.push_back(
        PathStep{end.line, found.binds_to, full_.size(), static_cast<size_t>(named)});
    found.makes_instance = true;
}

bool PathSearch::hidden(Found f, PathError& error) const {
    const PathInstance& it = insts_[f.inst];
    error = PathError{};
    error.kind = PathError::Kind::Hidden;
    error.at = it.pos;
    error.def = it.def;
    error.line = f.line;
    error.owner = insts_[first_[it.pos]].def;
    return false;
}

// The error of the first instance with the longest full name.
bool PathSearch::no_element(PathError& error) {
    size_t pos = full_.size();
    while (first_[pos] == kNone) --pos; // the root is at the place 0
    size_t k = first_[pos];
    error = PathError{};
    error.at = pos;
    error.def = insts_[k].def;
    // Its candidates do not end the path: X lines that make no instance, or
    // devices.
    const ElementLine* device = nullptr;
    for (const Candidate& c : candidates(k)) {
        if (c.line->kind() != RecordKind::SubcktCall) {
            if (device == nullptr) device = c.line;
            continue;
        }
        const SubcktCall& x = c.line->subckt_call();
        string_view subckt = c.line->text(x.subckt);
        const SubcktDef* def = bind(k, subckt);
        if (!follows(k, x, def, error.error)) {
            error.kind = PathError::Kind::NotFollowed;
            error.error.name.assign(def != nullptr ? def->name() : subckt);
            error.line = c.line;
            return false;
        }
    }
    if (device != nullptr) {
        error.kind = PathError::Kind::NotAnInstance;
        error.line = device;
        return false;
    }
    error.kind = PathError::Kind::NoSuchName;
    for (const ElementLine* line : lines_of(k)) {
        string_view name = line->name();
        auto same = [&](string_view other) { return equals_ignore_case(other, name); };
        if (std::none_of(error.names.begin(), error.names.end(), same)) {
            error.names.push_back(name);
        }
    }
    return false;
}

PathFinder::PathFinder(const Netlist& netlist, const TopLevel& top, dspf::DspfFiles* dspf)
    : netlist_(netlist), top_(top), dspf_(dspf) {}

const PathFinder::NameIndex& PathFinder::names_of(const Level& level) {
    auto known = names_.find(&level);
    if (known != names_.end()) return known->second;
    NameIndex& index = names_[&level];
    index.names.reserve(level.elements.size());
    for (std::uint32_t k = 0; k < level.elements.size(); ++k) {
        const string_view name = level.elements[k].name();
        index.names.emplace_back(name_hash(name), k);
        index.longest = std::max(index.longest, name.size());
    }
    std::sort(index.names.begin(), index.names.end());
    return index;
}

namespace {

// The names (subckt_key) of the X lines of `level` and of its branches, not
// of the definitions inside it; and the count of its element lines.
void add_callees(const Level& level, std::vector<std::string>& callees, size_t& lines) {
    lines += level.elements.size();
    for (const ElementLine& line : level.elements) {
        if (line.kind() != RecordKind::SubcktCall) continue;
        callees.push_back(subckt_key(line.text(line.subckt_call().subckt)));
    }
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) add_callees(branch.level, callees, lines);
    }
}

// The nodes of `next` that are in a cycle (a strongly connected component
// of more than one node, or a node that is its own successor), by Tarjan's
// algorithm without recursion. A definition that calls its own name is in a
// component with that name.
std::vector<bool> in_cycles(const std::vector<std::vector<std::uint32_t>>& next) {
    const size_t n = next.size();
    std::vector<std::uint32_t> index(n, UINT32_MAX);
    std::vector<std::uint32_t> low(n, 0);
    std::vector<bool> on_stack(n, false);
    std::vector<bool> cyclic(n, false);
    std::vector<std::uint32_t> stack;
    std::vector<std::pair<std::uint32_t, size_t>> calls; // (node, next successor)
    std::uint32_t counter = 0;
    for (std::uint32_t start = 0; start < n; ++start) {
        if (index[start] != UINT32_MAX) continue;
        calls.emplace_back(start, 0);
        index[start] = low[start] = counter++;
        stack.push_back(start);
        on_stack[start] = true;
        while (!calls.empty()) {
            const std::uint32_t v = calls.back().first;
            size_t& at = calls.back().second;
            if (at < next[v].size()) {
                const std::uint32_t w = next[v][at++];
                if (w == v) cyclic[v] = true;
                if (index[w] == UINT32_MAX) {
                    index[w] = low[w] = counter++;
                    stack.push_back(w);
                    on_stack[w] = true;
                    calls.emplace_back(w, 0);
                } else if (on_stack[w]) {
                    low[v] = std::min(low[v], index[w]);
                }
                continue;
            }
            calls.pop_back();
            if (!calls.empty()) {
                const std::uint32_t u = calls.back().first;
                low[u] = std::min(low[u], low[v]);
            }
            if (low[v] != index[v]) continue;
            std::vector<std::uint32_t> component;
            std::uint32_t w = UINT32_MAX;
            while (w != v) {
                w = stack.back();
                stack.pop_back();
                on_stack[w] = false;
                component.push_back(w);
            }
            if (component.size() > 1) {
                for (std::uint32_t c : component) cyclic[c] = true;
            }
        }
    }
    return cyclic;
}

} // namespace

const PathFinder::DefFacts& PathFinder::defs() {
    if (defs_ != nullptr) return *defs_;
    defs_.reset(new DefFacts);
    DefFacts& facts = *defs_;
    const std::vector<const SubcktDef*> all = all_definitions(netlist_);
    std::unordered_map<std::string, std::vector<std::uint32_t>> by_key;
    for (std::uint32_t d = 0; d < all.size(); ++d) {
        const std::string key = subckt_key(all[d]->name());
        by_key[key].push_back(d);
        if (all[d]->parent != nullptr) facts.nested.insert(key);
    }
    std::vector<std::string> ignored;
    size_t lines = 0;
    add_callees(netlist_.top, ignored, lines);
    std::unordered_map<std::string, std::vector<std::uint32_t>> callers;
    // The graph of the calls: a definition goes to the names it calls (the
    // nodes after the definitions), a name to its definitions
    std::vector<std::vector<std::uint32_t>> next(all.size());
    std::unordered_map<std::string, std::uint32_t> name_node;
    for (const auto& named : by_key) {
        name_node.emplace(named.first, static_cast<std::uint32_t>(next.size()));
        next.push_back(named.second);
    }
    std::vector<std::uint32_t> work;
    std::vector<std::string> callees;
    for (std::uint32_t d = 0; d < all.size(); ++d) {
        callees.clear();
        add_callees(all[d]->body, callees, lines);
        bool hot = false;
        for (const std::string& callee : callees) {
            callers[callee].push_back(d);
            hot = hot || facts.nested.count(callee) != 0;
            auto node = name_node.find(callee);
            if (node != name_node.end()) next[d].push_back(node->second);
        }
        if (hot && facts.hot.insert(all[d]).second) work.push_back(d);
    }
    // A definition that calls the name of a hot one is hot
    std::unordered_set<std::string> done;
    while (!work.empty()) {
        const std::uint32_t d = work.back();
        work.pop_back();
        const std::string key = subckt_key(all[d]->name());
        if (!done.insert(key).second) continue;
        auto of = callers.find(key);
        if (of == callers.end()) continue;
        for (std::uint32_t caller : of->second) {
            if (facts.hot.insert(all[caller]).second) work.push_back(caller);
        }
    }
    const std::vector<bool> cyclic = in_cycles(next);
    for (std::uint32_t d = 0; d < all.size(); ++d) {
        if (cyclic[d]) facts.cyclic.insert(all[d]);
    }
    facts.budget = 4 * (all.size() + lines) + 4000000;
    return facts;
}

bool PathFinder::find(const SubcktDef* root, string_view path, PathWant want, FoundPath& found,
                      PathError& error) {
    string_view full = trim_end(trim_start(path));
    if (full == ".") full = string_view();
    if (literal(root, full, want, found, error)) return true;
    bool readable = error.kind != PathError::Kind::EndsWithDot &&
                    error.kind != PathError::Kind::TooManyReadings;
    return dspf_ != nullptr && readable && flattened(root, full, want, found, error);
}

bool PathFinder::literal(const SubcktDef* root, string_view full, PathWant want, FoundPath& found,
                         PathError& error) {
    if (!full.empty() && full.back() == '.') {
        error = PathError{};
        error.kind = PathError::Kind::EndsWithDot;
        error.at = full.size();
        return false;
    }
    PathSearch search(*this, root, full);
    if (full.empty()) {
        search.root_path(found);
        return true;
    }
    return search.expand(error) && search.pick(want, found, error);
}

bool PathFinder::flattened(const SubcktDef* root, string_view full, PathWant want, FoundPath& found,
                           PathError& error) {
    // No DSPF file: no other reading
    if (dspf_->included().empty()) return false;
    const PathError literal_error = error;
    // The instance at `cut.at` (or the root), and its definition
    auto instance_at = [&](const Cut& cut, FoundPath& at, const SubcktDef*& def) {
        PathError ignored;
        if (!literal(root, cut.at, PathWant::Instance, at, ignored)) return false;
        if (!cut.at.empty() && !at.makes_instance) return false;
        def = cut.at.empty() ? root : at.binds_to;
        return true;
    };
    const std::vector<Cut> cuts = cuts_of(full);
    std::vector<string_view> names;
    for (const Cut& cut : cuts) {
        FoundPath above;
        const SubcktDef* def = nullptr;
        if (!names_after(full.substr(cut.rest_at), names) || !instance_at(cut, above, def)) {
            continue;
        }
        std::vector<const dspf::IncludedDspf*> of_def = dspf_->included_in(def);
        if (of_def.empty()) continue;
        const std::string& divider = of_def.front()->chars().divider;
        for (size_t run = names.size(); run > 0; --run) {
            std::string as_written = joined(names, run, divider);
            for (const std::string& name : {as_written, with_element_letter(as_written, divider)}) {
                if (name.empty()) continue;
                std::string read = cut.at.empty() ? name : std::string(cut.at) + "." + name;
                for (size_t k = run; k < names.size(); ++k) read += "." + std::string(names[k]);
                PathError ignored;
                if (!literal(root, read, want, found, ignored)) continue;
                found.flat = FlatReading{FlatReading::Kind::Element, of_def.front(), cut.rest_at,
                                         std::string()};
                return true;
            }
        }
        if (want != PathWant::Instance) continue;
        std::string prefix = ascii_lower(joined(names, names.size(), divider) + divider);
        if (const dspf::IncludedDspf* flat = dspf_->flattening(def, prefix)) {
            found = std::move(above);
            found.flat = FlatReading{FlatReading::Kind::Names, flat, cut.rest_at, prefix};
            return true;
        }
    }
    // A parasitic line, in the deepest instance that the path names
    for (const Cut& cut : cuts) {
        FoundPath above;
        const SubcktDef* def = nullptr;
        if (!instance_at(cut, above, def)) continue;
        std::vector<const dspf::IncludedDspf*> of_def = dspf_->included_in(def);
        if (of_def.empty()) break;
        string_view rest = full.substr(cut.rest_at);
        string_view first = rest.substr(0, rest.find('.'));
        const dspf::IncludedDspf* holder = nullptr;
        const dspf::ParasiticLine* line = nullptr;
        dspf::ReadError read;
        for (string_view name : {rest, first}) {
            if (!dspf_->parasitic_named(def, name, holder, line, read)) {
                error = PathError{};
                error.kind = PathError::Kind::DspfUnreadable;
                error.at = cut.rest_at;
                error.def = def;
                error.dspf = of_def.front();
                error.read_error = read.text();
                error.changed = read.changed;
                return false;
            }
            if (line == nullptr) continue;
            if (name.size() < rest.size()) {
                error = PathError{};
                error.kind = PathError::Kind::ParasiticNotInstance;
                error.at = cut.rest_at;
                error.def = def;
                error.dspf = holder;
                error.parasitic = line;
                return false;
            }
            found = std::move(above);
            found.parasitic = line;
            found.flat =
                FlatReading{FlatReading::Kind::Parasitic, holder, cut.rest_at, std::string()};
            return true;
        }
        error = literal_error;
        if (error.kind == PathError::Kind::NoSuchName && error.def == def) {
            error.dspf = of_def.front();
        }
        return false;
    }
    error = literal_error;
    return false;
}

} // namespace spice
