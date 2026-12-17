// The search of a path: the instances whose full names start it, in the
// order HSPICE creates them, and the element that it names.
#include "hier/path.h"

#include <algorithm>

#include "dspf/files.h"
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
struct PathInstance {
    const SubcktDef* def = nullptr; // null: the top level
    const ElementLine* line = nullptr;
    size_t pos = 0;
    size_t parent = kNone;
    std::unique_ptr<LevelScope> scope; // null: the top level
};

class PathSearch {
  public:
    PathSearch(PathFinder& finder, const SubcktDef* root, string_view full);

    // Makes the instances in creation order. False past kMaxPathInstances.
    bool expand(PathError& error);
    bool pick(PathWant want, FoundPath& found, PathError& error);
    // The path names the root.
    void root_path(FoundPath& found) { levels_to(0, found); }

  private:
    const ParamScope& scope_of(size_t k) const {
        const PathInstance& it = insts_[k];
        return it.scope != nullptr ? it.scope->scope : finder_.top_.scope;
    }
    PathLevel level_of(size_t k) const;
    std::vector<size_t> chain(size_t k) const;
    void context_of(size_t k, InstancePath& path, std::vector<const SubcktDef*>& expanding) const;
    std::vector<Candidate> candidates(size_t k);
    std::vector<const ElementLine*> lines_of(size_t k) const;
    void make(size_t k, const ElementLine& line, size_t pos, const SubcktDef* def);
    size_t element_place() const;
    void levels_to(size_t k, FoundPath& found);
    void found_path(Found end, PathPick pick, FoundPath& found);
    bool hidden(Found f, PathError& error) const;
    bool no_element(PathError& error);

    PathFinder& finder_;
    string_view full_;
    // The levels above the first instance: the text parents of the root (the
    // top level is not here) and the root, which is `insts_[0]`.
    std::vector<const SubcktDef*> root_defs_;
    std::vector<std::unique_ptr<LevelScope>> root_scopes_;
    std::vector<PathInstance> insts_; // in creation order
    std::vector<size_t> first_;       // by place in the path: the first instance there
    std::vector<size_t> sharing_;     // by place: the instances there
    std::vector<Found> found_x_;      // in creation order
    std::vector<Found> found_dev_;
};

PathSearch::PathSearch(PathFinder& finder, const SubcktDef* root, string_view full)
    : finder_(finder), full_(full), first_(full.size() + 2, kNone), sharing_(full.size() + 2, 0) {
    if (root != nullptr) {
        root_defs_ = text_parents(*root);
        root_defs_.push_back(root);
    }
    const ParamScope* above = &finder_.top_.scope;
    for (const SubcktDef* def : root_defs_) {
        ActiveBranches active;
        ParamScope scope = instance_scope(*above, *def, nullptr, active);
        root_scopes_.push_back(
            std::unique_ptr<LevelScope>(new LevelScope{std::move(scope), std::move(active)}));
        above = &root_scopes_.back()->scope;
    }
    PathInstance start;
    start.def = root;
    if (root != nullptr) {
        start.scope = std::move(root_scopes_.back());
        root_scopes_.pop_back();
    }
    insts_.push_back(std::move(start));
    first_[0] = 0;
    sharing_[0] = 1;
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

// The levels from the top to `k`, and the definitions that they expand;
// `path` and `expanding` keep their memory from one call to the next.
void PathSearch::context_of(size_t k, InstancePath& path,
                            std::vector<const SubcktDef*>& expanding) const {
    const TopLevel& top = finder_.top_;
    path.assign(1, PathLevel{&top.scope, &finder_.netlist_.top, &top.active.branches});
    for (size_t p = 0; p < root_scopes_.size(); ++p) {
        const LevelScope& level = *root_scopes_[p];
        path.push_back(PathLevel{&level.scope, &root_defs_[p]->body, &level.active.branches});
    }
    expanding.assign(root_defs_.begin(), root_defs_.end());
    size_t from = path.size();
    size_t defs_from = expanding.size();
    for (size_t at = k; at != kNone; at = insts_[at].parent) {
        if (insts_[at].scope != nullptr) path.push_back(level_of(at));
        if (at != 0) expanding.push_back(insts_[at].def); // the root is in root_defs_
    }
    std::reverse(path.begin() + static_cast<std::ptrdiff_t>(from), path.end());
    std::reverse(expanding.begin() + static_cast<std::ptrdiff_t>(defs_from), expanding.end());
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

// At each instance, an element whose name continues the path either ends it
// (found) or is an X line that makes the next instance.
bool PathSearch::expand(PathError& error) {
    InstancePath path;
    std::vector<const SubcktDef*> expanding;
    for (size_t k = 0; k < insts_.size(); ++k) {
        bool context_made = false; // `path` and `expanding` are those of `k`
        for (const Candidate& c : candidates(k)) {
            size_t end = insts_[k].pos + c.length;
            bool is_x = c.line->kind() == RecordKind::SubcktCall;
            if (end == full_.size()) {
                (is_x ? found_x_ : found_dev_).push_back(Found{k, c.line});
                continue;
            }
            if (!is_x) continue;
            if (!context_made) {
                context_of(k, path, expanding);
                context_made = true;
            }
            const SubcktDef* def = find_subckt(path, c.line->text(c.line->subckt_call().subckt));
            SelectError not_followed;
            if (!can_follow(c.line->subckt_call(), def, expanding, not_followed)) continue;
            if (insts_.size() >= kMaxPathInstances) {
                error = PathError{};
                error.kind = PathError::Kind::TooManyReadings;
                return false;
            }
            make(k, *c.line, end + 1, def);
        }
    }
    return true;
}

void PathSearch::make(size_t k, const ElementLine& line, size_t pos, const SubcktDef* def) {
    ActiveBranches active;
    ParamScope scope = instance_scope(scope_of(k), *def, &line, active);
    PathInstance made;
    made.def = def;
    made.line = &line;
    made.pos = pos;
    made.parent = k;
    made.scope.reset(new LevelScope{std::move(scope), std::move(active)});
    if (first_[pos] == kNone) first_[pos] = insts_.size();
    sharing_[pos] += 1;
    insts_.push_back(std::move(made));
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
        size_t sharing = at == 0 ? 1 : sharing_[it.pos];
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
    if (!can_follow(x, found.binds_to, expanding, found.not_followed)) {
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
    found.steps.push_back(PathStep{end.line, found.binds_to, full_.size(), found_x_.size()});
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
    InstancePath path;
    std::vector<const SubcktDef*> expanding;
    context_of(k, path, expanding);
    for (const Candidate& c : candidates(k)) {
        if (c.line->kind() != RecordKind::SubcktCall) {
            if (device == nullptr) device = c.line;
            continue;
        }
        const SubcktCall& x = c.line->subckt_call();
        string_view subckt = c.line->text(x.subckt);
        const SubcktDef* def = find_subckt(path, subckt);
        if (!can_follow(x, def, expanding, error.error)) {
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
