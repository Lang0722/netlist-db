// The facts of the hierarchy: a reader of the counting walk, run from the
// root, then from each definition that no walk has reached yet: the top
// level when the root is a subckt, the definitions that no X line calls,
// then the others, in the order of `all_definitions`.
#include "hier/facts.h"

#include <algorithm>
#include <map>
#include <tuple>
#include <unordered_set>
#include <utility>

#include "hier/count.h"
#include "hier/roots.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::size_t;
using std::string_view;

// What the lines of one instance give at its own level. The uses of the
// reader are these: two instances that give the same are one use, so the
// counts of an instance hold a few uses, not one for each line below it.
struct LevelFacts {
    const SubcktDef* def = nullptr; // null: the top level
    // (the index of the X line in HierFacts::x_lines, the definition it binds to)
    std::vector<std::pair<size_t, const SubcktDef*>> bindings;
    std::vector<size_t> problems;                  // in FactsReader::problems
    std::vector<size_t> rejected;                  // in FactsReader::rejected
    std::vector<std::pair<size_t, Count>> devices; // (in FactsReader::devices, count)
};

class FactsReader : public CountReader {
  public:
    explicit FactsReader(HierFacts& facts) : facts_(facts) {}

    bool reads_values() const override { return true; }
    void enter(const ElementLine* line, const SubcktDef* def, CountWalk& walk) override;
    void leave(const ElementLine* line, CountWalk& walk) override;
    void element(const ElementLine& line, CountWalk& walk) override;
    void subckt_line(const ElementLine& line, const SubcktDef* def, CountWalk& walk) override;
    void instance(const ElementLine& line, const SubcktDef& def, const ParamScope* child,
                  CountWalk& walk) override;
    void problem(const ElementLine* line, string_view name, const SelectError& error,
                 CountWalk& walk) override;

    std::vector<LevelFacts> levels;           // by use
    std::vector<HierFacts::Devices> devices;  // with no count
    std::vector<HierFacts::Problem> problems; // with no count
    std::vector<HierFacts::Rejected> rejected; // with no count

  private:
    void add_rejected(const ElementLine& line, CountWalk& walk);

    HierFacts& facts_;
    std::vector<LevelFacts> reading_; // of the levels being read
    std::unordered_map<std::string, Use> level_uses_;
    MemoKey key_;
    std::unordered_map<const ElementLine*, size_t> x_lines_;
    std::unordered_map<std::uint32_t, size_t> device_kinds_; // by kind and letter
    using ProblemKey =
        std::tuple<const ElementLine*, const SubcktDef*, const SubcktDef*, std::string>;
    std::map<ProblemKey, size_t> problem_index_;
    const SubcktDef* binds_to_ = nullptr; // of the X line read last
    ValueChecks checks_;
    std::vector<RejectedValue> found_; // at the line being read
    using RejectedKey = std::tuple<const ElementLine*, const SubcktDef*, std::string>;
    std::map<RejectedKey, size_t> rejected_index_;
};

void FactsReader::enter(const ElementLine*, const SubcktDef* def, CountWalk&) {
    reading_.emplace_back();
    reading_.back().def = def;
}

void FactsReader::leave(const ElementLine*, CountWalk& walk) {
    LevelFacts& level = reading_.back();
    std::sort(level.devices.begin(), level.devices.end());
    key_.bytes.clear();
    key_.add(reinterpret_cast<std::uintptr_t>(level.def));
    key_.add(level.bindings.size());
    for (const auto& binding : level.bindings) {
        key_.add(binding.first);
        key_.add(reinterpret_cast<std::uintptr_t>(binding.second));
    }
    key_.add(level.problems.size());
    for (size_t problem : level.problems) key_.add(problem);
    key_.add(level.rejected.size());
    for (size_t rejected : level.rejected) key_.add(rejected);
    for (const auto& device : level.devices) {
        key_.add(device.first);
        key_.add(device.second);
    }
    auto known = level_uses_.emplace(key_.bytes, static_cast<Use>(levels.size()));
    if (known.second) levels.push_back(std::move(level));
    reading_.pop_back();
    walk.count(known.first->second);
}

void FactsReader::element(const ElementLine& line, CountWalk& walk) {
    checks_.element(line, walk.path(), walk.selector(), found_);
    add_rejected(line, walk);
    string_view name = line.name();
    auto letter = static_cast<unsigned char>(name.empty() ? 0 : ascii_lower(name.front()));
    std::uint32_t kind = static_cast<std::uint32_t>(line.kind()) << 8 | letter;
    auto known = device_kinds_.emplace(kind, devices.size());
    if (known.second) {
        devices.push_back(HierFacts::Devices{line.kind(), static_cast<char>(letter), 0});
    }
    std::vector<std::pair<size_t, Count>>& counts = reading_.back().devices;
    for (auto& count : counts) {
        if (count.first == known.first->second) {
            count.second += 1;
            return;
        }
    }
    counts.emplace_back(known.first->second, 1);
}

void FactsReader::subckt_line(const ElementLine& line, const SubcktDef* def, CountWalk& walk) {
    binds_to_ = def;
    auto known = x_lines_.emplace(&line, facts_.x_lines.size());
    if (known.second) {
        facts_.x_line_index.emplace(&line, facts_.x_lines.size());
        facts_.x_lines.push_back(HierFacts::XLine{&line, walk.definition(), {}});
    }
    reading_.back().bindings.emplace_back(known.first->second, def);
}

void FactsReader::instance(const ElementLine& line, const SubcktDef&, const ParamScope* child,
                           CountWalk& walk) {
    if (child == nullptr) return;
    ValueChecks::passed(line, *child, found_);
    add_rejected(line, walk);
}

// The problems in `found_`, of `line` at the level being read.
void FactsReader::add_rejected(const ElementLine& line, CountWalk& walk) {
    for (RejectedValue& what : found_) {
        RejectedKey key{&line, walk.definition(), what.key()};
        auto known = rejected_index_.emplace(std::move(key), rejected.size());
        if (known.second) {
            rejected.push_back(HierFacts::Rejected{&line, walk.definition(), std::move(what), 0});
        }
        reading_.back().rejected.push_back(known.first->second);
    }
}

// An X line with no definition is in its bindings.
void FactsReader::problem(const ElementLine* line, string_view name, const SelectError& error,
                          CountWalk& walk) {
    if (error.kind == SelectError::Kind::NoSubckt) return;
    const SubcktDef* binds_to = line != nullptr ? binds_to_ : nullptr;
    ProblemKey key{line, walk.definition(), binds_to, error.message()};
    auto known = problem_index_.emplace(key, problems.size());
    if (known.second) {
        HierFacts::Problem problem;
        problem.line = line;
        problem.owner = walk.definition();
        problem.binds_to = binds_to;
        problem.error = error;
        problem.path = walk.prefix() + std::string(name);
        problems.push_back(std::move(problem));
    }
    reading_.back().problems.push_back(known.first->second);
}

// The subckt names that the X lines of `level` and below call, as keys.
void add_called(const Level& level, std::unordered_set<std::string>& called) {
    for (const ElementLine& line : level.elements) {
        if (line.kind() == RecordKind::SubcktCall) {
            called.insert(subckt_key(line.text(line.subckt_call().subckt)));
        }
    }
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) add_called(branch.level, called);
    }
    for (const SubcktDef& def : level.subckts) add_called(def.body, called);
}

// Gathers the counts of each run into the facts.
class Facts {
  public:
    Facts(const Netlist& netlist, const SubcktDef* root);
    HierFacts result() { return std::move(facts_); }

  private:
    void add_root_run(const Counts& counts);
    void add_unreached_run(const Counts& counts);
    bool is_reached(const SubcktDef* owner) const;
    void mark_unknown_copies();
    void count_x_lines();

    HierFacts facts_;
    FactsReader reader_;
    std::vector<bool> walked_;              // by definition: a run reached it
    std::vector<Count> unreached_problems_; // by problem of the reader
};

// In use order: levels in the order the walk left them.
Counts sorted(const Counts& counts) {
    Counts in_order = counts;
    std::sort(in_order.begin(), in_order.end());
    return in_order;
}

// The binding of `def` in `bindings`, a new one when none.
HierFacts::Binding& binding_of(std::vector<HierFacts::Binding>& bindings, const SubcktDef* def) {
    for (HierFacts::Binding& binding : bindings) {
        if (binding.def == def) return binding;
    }
    bindings.push_back(HierFacts::Binding{def, 0});
    return bindings.back();
}

Facts::Facts(const Netlist& netlist, const SubcktDef* root) : reader_(facts_) {
    facts_.root = root;
    for (const SubcktDef* def : all_definitions(netlist)) {
        facts_.definition_index.emplace(def, facts_.definitions.size());
        facts_.definitions.push_back(HierFacts::Definition{def, 0, false, true, 0});
    }
    walked_.assign(facts_.definitions.size(), false);
    CountWalk walk(netlist, reader_);
    Counts counts;
    walk.run(root, counts);
    add_root_run(counts);

    if (root != nullptr) {
        walk.run(nullptr, counts);
        add_unreached_run(counts);
    }
    std::unordered_set<std::string> called;
    add_called(netlist.top, called);
    for (bool uncalled : {true, false}) {
        for (size_t k = 0; k < facts_.definitions.size(); ++k) {
            const SubcktDef* def = facts_.definitions[k].def;
            if (walked_[k] || (uncalled && called.count(subckt_key(def->name())) != 0)) continue;
            walk.run(def, counts);
            add_unreached_run(counts);
        }
    }
    for (size_t k = 0; k < unreached_problems_.size(); ++k) {
        if (unreached_problems_[k] == 0) continue;
        facts_.unreached_problems.push_back(reader_.problems[k]);
        facts_.unreached_problems.back().count = unreached_problems_[k];
    }
    mark_unknown_copies();
    count_x_lines();
}

bool Facts::is_reached(const SubcktDef* owner) const {
    if (owner == nullptr) return facts_.root == nullptr;
    return facts_.definition(owner)->reached;
}

void Facts::add_root_run(const Counts& counts) {
    std::vector<Count> devices(reader_.devices.size(), 0);
    std::vector<Count> problems(reader_.problems.size(), 0);
    std::vector<Count> rejected(reader_.rejected.size(), 0);
    for (const auto& [use, count] : sorted(counts)) {
        const LevelFacts& level = reader_.levels[use];
        if (level.def != nullptr) {
            size_t at = facts_.definition_index.at(level.def);
            HierFacts::Definition& def = facts_.definitions[at];
            def.copies = add_counts(def.copies, count);
            def.reached = true;
            walked_[at] = true;
            facts_.instances = add_counts(facts_.instances, count);
        }
        for (const auto& [x_line, def] : level.bindings) {
            HierFacts::Binding& binding = binding_of(facts_.x_lines[x_line].bindings, def);
            binding.count = add_counts(binding.count, count);
        }
        for (const auto& [device, n] : level.devices) {
            devices[device] = add_counts(devices[device], multiply_counts(n, count));
        }
        for (size_t problem : level.problems) {
            problems[problem] = add_counts(problems[problem], count);
        }
        for (size_t k : level.rejected) rejected[k] = add_counts(rejected[k], count);
    }
    for (size_t k = 0; k < devices.size(); ++k) {
        facts_.devices.push_back(reader_.devices[k]);
        facts_.devices.back().count = devices[k];
    }
    std::sort(facts_.devices.begin(), facts_.devices.end(),
              [](const HierFacts::Devices& a, const HierFacts::Devices& b) {
                  return std::make_pair(a.kind, a.letter) < std::make_pair(b.kind, b.letter);
              });
    for (size_t k = 0; k < problems.size(); ++k) {
        facts_.problems.push_back(reader_.problems[k]);
        facts_.problems.back().count = problems[k];
    }
    for (size_t k = 0; k < rejected.size(); ++k) {
        facts_.rejected.push_back(reader_.rejected[k]);
        facts_.rejected.back().count = rejected[k];
    }
}

// The bindings and problems of the lines written where the root does not
// reach.
void Facts::add_unreached_run(const Counts& counts) {
    unreached_problems_.resize(reader_.problems.size(), 0);
    for (const auto& [use, count] : sorted(counts)) {
        const LevelFacts& level = reader_.levels[use];
        if (level.def != nullptr) walked_[facts_.definition_index.at(level.def)] = true;
        for (const auto& [x_line, def] : level.bindings) {
            HierFacts::XLine& x = facts_.x_lines[x_line];
            if (!is_reached(x.owner)) (void)binding_of(x.bindings, def);
        }
        for (size_t problem : level.problems) {
            if (is_reached(reader_.problems[problem].owner)) continue;
            unreached_problems_[problem] = add_counts(unreached_problems_[problem], count);
        }
    }
}

// Below an X line that the walk refuses on a path from the root, by the
// bindings of the X lines.
void Facts::mark_unknown_copies() {
    std::vector<const SubcktDef*> unknown;
    for (const HierFacts::Problem& problem : facts_.problems) {
        bool refused = problem.error.kind == SelectError::Kind::Recursive ||
                       problem.error.kind == SelectError::Kind::TooDeep;
        if (refused && problem.binds_to != nullptr) unknown.push_back(problem.binds_to);
    }
    std::unordered_map<const SubcktDef*, std::vector<const SubcktDef*>> calls;
    for (const HierFacts::XLine& x : facts_.x_lines) {
        for (const HierFacts::Binding& b : x.bindings) {
            if (b.def != nullptr && x.owner != nullptr) calls[x.owner].push_back(b.def);
        }
    }
    while (!unknown.empty()) {
        const SubcktDef* def = unknown.back();
        unknown.pop_back();
        HierFacts::Definition& facts = facts_.definitions[facts_.definition_index.at(def)];
        if (!facts.copies_known) continue;
        facts.copies_known = false;
        auto below = calls.find(def);
        if (below == calls.end()) continue;
        unknown.insert(unknown.end(), below->second.begin(), below->second.end());
    }
}

void Facts::count_x_lines() {
    std::vector<size_t> seen; // the definitions of the bindings of a line
    for (const HierFacts::XLine& x : facts_.x_lines) {
        seen.clear();
        for (const HierFacts::Binding& binding : x.bindings) {
            if (binding.def == nullptr) continue;
            size_t at = facts_.definition_index.at(binding.def);
            if (std::find(seen.begin(), seen.end(), at) != seen.end()) continue;
            seen.push_back(at);
            ++facts_.definitions[at].x_lines;
        }
    }
}

} // namespace

const HierFacts::Definition* HierFacts::definition(const SubcktDef* def) const {
    auto at = definition_index.find(def);
    return at == definition_index.end() ? nullptr : &definitions[at->second];
}

const HierFacts::XLine* HierFacts::x_line(const ElementLine* line) const {
    auto at = x_line_index.find(line);
    return at == x_line_index.end() ? nullptr : &x_lines[at->second];
}

HierFacts hierarchy_facts(const Netlist& netlist, const SubcktDef* root) {
    return Facts(netlist, root).result();
}

} // namespace spice
