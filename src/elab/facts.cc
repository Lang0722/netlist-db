#include "elab/facts.h"

#include <map>
#include <utility>

#include "hier/roots.h"
#include "text/chars.h"

namespace spice {

namespace {

// Whether the elaboration does not go below the X line, whose instance would have its number of
// nodes: the line is in an instance of the subckt that it calls, or too many levels down
bool is_open_end(const BlackBox& line) {
    return line.def != nullptr && line.nodes.size() == line.def->def->ports.size();
}

// Reads the cells of a circuit into the facts.
class Facts {
  public:
    Facts(const Netlist& netlist, const Circuit& circuit);
    HierFacts result() { return std::move(facts_); }

  private:
    HierFacts::Definition& definition(const SubcktDef* def) {
        return facts_.definitions[facts_.definition_index.at(def)];
    }
    void add_bindings(const Cell& cell);
    void add_binding(const ElementLine& line, const SubcktDef* owner, const SubcktDef* def,
                     Count count);
    void add_devices(const Cell& cell);
    void mark_unknown_copies();

    const Circuit& circuit_;
    HierFacts facts_;
    std::map<std::pair<RecordKind, char>, Count> devices_;
};

Facts::Facts(const Netlist& netlist, const Circuit& circuit) : circuit_(circuit) {
    for (const SubcktDef* def : all_definitions(netlist)) {
        facts_.definition_index.emplace(def, facts_.definitions.size());
        facts_.definitions.push_back(HierFacts::Definition{def, 0, true});
    }
    for (const Cell& cell : circuit.cells) {
        if (cell.def == nullptr) continue;
        Count& copies = definition(cell.def).copies;
        copies = add_counts(copies, cell.copies);
        facts_.instances = add_counts(facts_.instances, cell.copies);
    }
    const Cell& root = circuit.cells[circuit.root_cell];
    for (const Cell& cell : circuit.cells) {
        // A cell with no copies can be one of a definition that the root reaches: what it is in
        // an instance of a definition that the root does not reach
        const bool is_reached = cell.def == nullptr ? root.def == nullptr
                                                    : definition(cell.def).copies != 0;
        if (cell.copies == 0 && is_reached) continue;
        add_bindings(cell);
        if (cell.copies != 0) add_devices(cell);
    }
    for (const auto& [kind, count] : devices_) {
        facts_.devices.push_back(HierFacts::Devices{kind.first, kind.second, count});
    }
    mark_unknown_copies();
}

void Facts::add_bindings(const Cell& cell) {
    for (const Call& call : cell.calls) {
        add_binding(*call.line, cell.def, circuit_.cells[call.cell].def, cell.copies);
    }
    for (const BlackBox& line : cell.black_boxes) {
        add_binding(*line.line, cell.def, line.def, cell.copies);
    }
}

void Facts::add_binding(const ElementLine& line, const SubcktDef* owner, const SubcktDef* def,
                        Count count) {
    const auto [at, is_new] = facts_.x_line_index.emplace(&line, facts_.x_lines.size());
    if (is_new) facts_.x_lines.push_back(HierFacts::XLine{&line, owner, {}});
    std::vector<HierFacts::Binding>& bindings = facts_.x_lines[at->second].bindings;
    for (HierFacts::Binding& binding : bindings) {
        if (binding.def != def) continue;
        binding.count = add_counts(binding.count, count);
        return;
    }
    bindings.push_back(HierFacts::Binding{def, count});
}

void Facts::add_devices(const Cell& cell) {
    for_each_list(cell, [&](const auto& list) {
        for (const auto& device : list) {
            const ElementLine& line = *device.line;
            if (line.kind() == RecordKind::SubcktCall) return;
            Count& count = devices_[{line.kind(), ascii_lower(line.name().front())}];
            count = add_counts(count, cell.copies);
        }
    });
}

void Facts::mark_unknown_copies() {
    for (const ElabProblem& problem : circuit_.problems) {
        if (problem.kind != ElabProblem::Kind::TooLarge) continue;
        for (HierFacts::Definition& def : facts_.definitions) def.copies_known = false;
        return;
    }
    std::vector<const SubcktDef*> unknown;
    std::unordered_map<const SubcktDef*, std::vector<const SubcktDef*>> calls;
    for (const Cell& cell : circuit_.cells) {
        if (cell.copies == 0) continue;
        for (const BlackBox& line : cell.black_boxes) {
            if (is_open_end(line)) unknown.push_back(line.def);
        }
    }
    if (unknown.empty()) return;
    for (const HierFacts::XLine& x : facts_.x_lines) {
        for (const HierFacts::Binding& b : x.bindings) {
            if (b.def != nullptr && x.owner != nullptr) calls[x.owner].push_back(b.def);
        }
    }
    while (!unknown.empty()) {
        HierFacts::Definition& facts = definition(unknown.back());
        unknown.pop_back();
        if (!facts.copies_known) continue;
        facts.copies_known = false;
        const std::vector<const SubcktDef*>& below = calls[facts.def];
        unknown.insert(unknown.end(), below.begin(), below.end());
    }
}

} // namespace

const HierFacts::Definition* HierFacts::definition(const SubcktDef* def) const {
    const auto at = definition_index.find(def);
    return at == definition_index.end() ? nullptr : &definitions[at->second];
}

const HierFacts::XLine* HierFacts::x_line(const ElementLine* line) const {
    const auto at = x_line_index.find(line);
    return at == x_line_index.end() ? nullptr : &x_lines[at->second];
}

HierFacts hierarchy_facts(const Netlist& netlist, const Circuit& circuit) {
    return Facts(netlist, circuit).result();
}

} // namespace spice
