// The facts of the hierarchy: a reader of the cell walk, run from the root,
// then from each definition that no walk has reached yet: the top level when
// the root is a subckt, the definitions that no X line calls, then the others,
// in the order of `all_definitions`. The facts of a cell count for each of its
// instances.
#include "elab/facts.h"

#include <algorithm>
#include <map>
#include <tuple>
#include <unordered_set>
#include <utility>

#include "hier/cells.h"
#include "hier/roots.h"
#include "netlist/level_walk.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::size_t;
using std::string_view;

// What the lines of a cell give at its own level
struct CellFacts {
    const SubcktDef* def = nullptr; // null: the top level
    // (the index of the X line in HierFacts::x_lines, the definition it binds to)
    std::vector<std::pair<size_t, const SubcktDef*>> bindings;
    std::vector<size_t> problems;                  // in FactsWalk::problems
    std::vector<size_t> rejected;                  // in FactsWalk::rejected
    std::vector<std::pair<size_t, Count>> devices; // (in FactsWalk::devices, count)
    struct Missing {
        size_t name = 0;                    // in FactsWalk::missing
        const ElementLine* first = nullptr; // the first line that names it
        size_t lines = 0;
    };
    std::vector<Missing> missing;
};

class FactsWalk : public CellWalk {
  public:
    using HierarchyWalk::top;
    FactsWalk(const Netlist& netlist, HierFacts& facts) : CellWalk(netlist, true), facts_(facts) {}

    std::vector<CellFacts> cells;              // by CellId
    std::vector<HierFacts::Devices> devices;   // with no count
    std::vector<HierFacts::Problem> problems;  // with no count
    std::vector<HierFacts::Rejected> rejected; // with no count
    std::vector<MissingCard> missing;
    std::unordered_set<const SubcktDef*> walked; // the definitions that a run reached

  protected:
    void enter() override;
    void element(const ElementLine& line) override;
    void subckt_line(const ElementLine& line, const SubcktDef* def) override;
    void passed(const ElementLine& line, const ParamScope& child) override;
    void problem(const ElementLine* line, SelectError error) override;
    void leave() override;

  private:
    void add_rejected(const ElementLine& line);
    void add_missing(const ElementLine& line, const MissingCard& what);

    HierFacts& facts_;
    std::vector<CellFacts> reading_; // of the levels being read
    // Of each of them: a name (in `missing`) to its place in CellFacts::missing
    std::vector<std::unordered_map<size_t, size_t>> missing_places_;
    std::unordered_map<std::uint32_t, size_t> device_kinds_; // by kind and letter
    using ProblemKey = std::tuple<const ElementLine*, const IfBlock*, const SubcktDef*,
                                  const SubcktDef*, std::string>;
    std::map<ProblemKey, size_t> problem_index_;
    ValueChecks checks_;
    std::vector<RejectedValue> found_; // at the line being read
    using RejectedKey = std::tuple<const ElementLine*, const SubcktDef*, std::string>;
    std::map<RejectedKey, size_t> rejected_index_;
    using MissingKey = std::tuple<RecordKind, const Item<Model>*, std::string>;
    std::map<MissingKey, size_t> missing_index_; // by the name in lower case
};

void FactsWalk::enter() {
    reading_.emplace_back();
    missing_places_.emplace_back();
    reading_.back().def = path().back().def;
    walked.insert(reading_.back().def);
}

void FactsWalk::leave() {
    const CellFacts& cell = reading_.back();
    Digest content;
    content.add(cell.bindings.size());
    for (const auto& [x_line, def] : cell.bindings) {
        content.add(x_line);
        content.add_pointer(def);
    }
    content.add(cell.problems.size());
    for (size_t problem : cell.problems) content.add(problem);
    content.add(cell.rejected.size());
    for (size_t k : cell.rejected) content.add(k);
    content.add(cell.missing.size());
    for (const CellFacts::Missing& missing_here : cell.missing) {
        content.add(missing_here.name);
        content.add(missing_here.lines);
    }
    for (const auto& [device, count] : cell.devices) {
        content.add(device);
        content.add(count);
    }
    if (new_cell(content)) cells.push_back(std::move(reading_.back()));
    reading_.pop_back();
    missing_places_.pop_back();
}

void FactsWalk::element(const ElementLine& line) {
    // (a line with an error of the parser gets no second one)
    if (!line.has_error()) {
        MissingCard no_card;
        checks_.element(line, path(), selector(), found_, no_card);
        add_rejected(line);
        if (!no_card.model.empty()) add_missing(line, no_card);
    }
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

void FactsWalk::subckt_line(const ElementLine& line, const SubcktDef* def) {
    auto known = facts_.x_line_index.emplace(&line, facts_.x_lines.size());
    if (known.second) facts_.x_lines.push_back(HierFacts::XLine{&line, path().back().def, {}});
    reading_.back().bindings.emplace_back(known.first->second, def);
}

void FactsWalk::passed(const ElementLine& line, const ParamScope& child) {
    if (line.has_error()) return;
    ValueChecks::passed(line, child, found_);
    add_rejected(line);
}

// The problems in `found_`, of `line` at the level being read.
void FactsWalk::add_rejected(const ElementLine& line) {
    const SubcktDef* owner = path().back().def;
    for (RejectedValue& what : found_) {
        RejectedKey key{&line, owner, what.key()};
        auto known = rejected_index_.emplace(std::move(key), rejected.size());
        if (known.second) {
            rejected.push_back(HierFacts::Rejected{&line, owner, std::move(what), 0});
        }
        reading_.back().rejected.push_back(known.first->second);
    }
}

void FactsWalk::add_missing(const ElementLine& line, const MissingCard& what) {
    MissingKey key{line.kind(), what.card, ascii_lower(what.model)};
    const auto [known, is_new] = missing_index_.emplace(std::move(key), missing.size());
    if (is_new) missing.push_back(what);
    std::vector<CellFacts::Missing>& here = reading_.back().missing;
    const auto [place, is_first] = missing_places_.back().emplace(known->second, here.size());
    if (is_first) here.push_back(CellFacts::Missing{known->second, &line, 0});
    ++here[place->second].lines;
}

// An X line with no definition is in its bindings.
void FactsWalk::problem(const ElementLine* line, SelectError error) {
    if (error.kind == SelectError::Kind::NoSubckt) return;
    const SubcktDef* owner = path().back().def;
    // An X line was the last one bound (`subckt_line`).
    const SubcktDef* binds_to = line != nullptr ? reading_.back().bindings.back().second : nullptr;
    ProblemKey key{line, error.block, owner, binds_to, error.message()};
    auto known = problem_index_.emplace(std::move(key), problems.size());
    if (known.second) {
        HierFacts::Problem problem;
        problem.line = line;
        problem.owner = owner;
        problem.binds_to = binds_to;
        problem.error = std::move(error);
        problem.path = prefix() + std::string(line != nullptr ? line->name() : "if");
        problems.push_back(std::move(problem));
    }
    reading_.back().problems.push_back(known.first->second);
}

// The binding of `def` in `bindings`, a new one when none.
HierFacts::Binding& binding_of(std::vector<HierFacts::Binding>& bindings, const SubcktDef* def) {
    for (HierFacts::Binding& binding : bindings) {
        if (binding.def == def) return binding;
    }
    bindings.push_back(HierFacts::Binding{def, 0});
    return bindings.back();
}

// Appends to `out` the items of `list` that some instance has, with their
// counts.
template <class T>
void add_counted(const std::vector<T>& list, const std::vector<Count>& counts,
                 std::vector<T>& out) {
    for (size_t k = 0; k < list.size(); ++k) {
        if (counts[k] == 0) continue;
        out.push_back(list[k]);
        out.back().count = counts[k];
    }
}

// Sums the cells of each run into the facts.
class Facts {
  public:
    Facts(const Netlist& netlist, const SubcktDef* root);
    HierFacts result() { return std::move(facts_); }

  private:
    void add_root_run(CellId root);
    void add_unreached_runs(const std::vector<CellId>& roots);
    void add_missing(const CellFacts& cell, bool reached);
    bool is_reached(const SubcktDef* owner) const;
    void mark_unknown_copies();

    HierFacts facts_;
    FactsWalk walk_;
    // By the name (in FactsWalk::missing) and the definition: in HierFacts::missing_models
    std::map<std::pair<size_t, const SubcktDef*>, size_t> missing_index_;
};

Facts::Facts(const Netlist& netlist, const SubcktDef* root) : walk_(netlist, facts_) {
    facts_.root = root;
    for (const SubcktDef* def : all_definitions(netlist)) {
        facts_.definition_index.emplace(def, facts_.definitions.size());
        facts_.definitions.push_back(HierFacts::Definition{def, 0, true});
    }
    walk_.run(root);
    add_root_run(walk_.root());
    // (this reads each top-level parameter, so it comes first)
    facts_.undefined_top_params = undefined_top_params(netlist, walk_.top());
    facts_.statistical_calls = walk_.statistical_calls();

    std::vector<CellId> roots;
    auto run = [&](const SubcktDef* from) {
        walk_.run(from);
        roots.push_back(walk_.root());
    };
    if (root != nullptr) run(nullptr);
    std::unordered_set<std::string> called;
    for_each_level(netlist.top, [&](const Level& level) {
        for (const ElementLine& line : level.elements) {
            if (line.kind() == RecordKind::SubcktCall) {
                called.insert(subckt_key(line.text(line.subckt_call().subckt)));
            }
        }
    });
    for (bool uncalled : {true, false}) {
        for (const HierFacts::Definition& facts : facts_.definitions) {
            const SubcktDef* def = facts.def;
            if (walk_.walked.count(def) != 0) continue;
            if (uncalled && called.count(subckt_key(def->name())) != 0) continue;
            run(def);
        }
    }
    add_unreached_runs(roots);
    mark_unknown_copies();
}

bool Facts::is_reached(const SubcktDef* owner) const {
    if (owner == nullptr) return facts_.root == nullptr;
    return facts_.definition(owner)->copies != 0;
}

void Facts::add_root_run(CellId root) {
    std::vector<Count> devices(walk_.devices.size(), 0);
    std::vector<Count> problems(walk_.problems.size(), 0);
    std::vector<Count> rejected(walk_.rejected.size(), 0);
    const std::vector<Count> copies = walk_.copies({root});
    for (size_t k = 0; k < copies.size(); ++k) {
        const CellFacts& cell = walk_.cells[k];
        const Count count = copies[k];
        if (cell.def != nullptr) {
            HierFacts::Definition& def =
                facts_.definitions[facts_.definition_index.at(cell.def)];
            def.copies = add_counts(def.copies, count);
            facts_.instances = add_counts(facts_.instances, count);
        }
        for (const auto& [x_line, def] : cell.bindings) {
            HierFacts::Binding& binding = binding_of(facts_.x_lines[x_line].bindings, def);
            binding.count = add_counts(binding.count, count);
        }
        for (const auto& [device, n] : cell.devices) {
            devices[device] = add_counts(devices[device], multiply_counts(n, count));
        }
        for (size_t problem : cell.problems) {
            problems[problem] = add_counts(problems[problem], count);
        }
        for (size_t at : cell.rejected) rejected[at] = add_counts(rejected[at], count);
        if (count != 0) add_missing(cell, true);
    }
    add_counted(walk_.devices, devices, facts_.devices);
    std::sort(facts_.devices.begin(), facts_.devices.end(),
              [](const HierFacts::Devices& a, const HierFacts::Devices& b) {
                  return std::make_pair(a.kind, a.letter) < std::make_pair(b.kind, b.letter);
              });
    add_counted(walk_.problems, problems, facts_.problems);
    add_counted(walk_.rejected, rejected, facts_.rejected);
}

// The bindings and problems of the lines written where the root does not
// reach.
void Facts::add_unreached_runs(const std::vector<CellId>& roots) {
    std::vector<Count> problems(walk_.problems.size(), 0);
    const std::vector<Count> copies = walk_.copies(roots);
    for (size_t k = 0; k < copies.size(); ++k) {
        if (copies[k] == 0) continue;
        const CellFacts& cell = walk_.cells[k];
        if (is_reached(cell.def)) continue;
        for (const auto& [x_line, def] : cell.bindings) {
            (void)binding_of(facts_.x_lines[x_line].bindings, def);
        }
        for (size_t problem : cell.problems) {
            problems[problem] = add_counts(problems[problem], copies[k]);
        }
        add_missing(cell, false);
    }
    add_counted(walk_.problems, problems, facts_.unreached_problems);
}

// Two cells of one definition have the same lines, but for their `.if` branches.
void Facts::add_missing(const CellFacts& cell, bool reached) {
    for (const CellFacts::Missing& missing : cell.missing) {
        const auto [at, is_new] = missing_index_.emplace(std::pair(missing.name, cell.def),
                                                         facts_.missing_models.size());
        if (is_new) {
            facts_.missing_models.push_back(HierFacts::MissingModel{
                walk_.missing[missing.name], missing.first, cell.def, 0, reached});
        }
        size_t& lines = facts_.missing_models[at->second].lines;
        lines = std::max(lines, missing.lines);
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
