// The `.ic` and `.nodeset` lines: the voltages that they give the nodes of a cell. The rules are
// those that the decks `ic_*` and `nodeset_*` of scripts/hspice_kit/analyses measured.
#include <string>
#include <string_view>
#include <vector>

#include "elab/elaborator.h"
#include "netlist/connect.h"
#include "netlist/level_nets.h"
#include "spice/levels.h"

namespace spice {

namespace {

// The lines of a level in netlist order, with those of the `.if` branches that are taken
std::vector<const Item<NodeVoltage>*> voltage_lines(const Level& level,
                                                    const std::vector<const Level*>& branches,
                                                    bool is_held) {
    return is_held ? in_order(level, branches, &Level::initial_conditions,
                              &BlockPlace::initial_conditions)
                   : in_order(level, branches, &Level::nodesets, &BlockPlace::nodesets);
}

// "`.ic v(n)`: " and `what`
std::string message(const StartVoltage& given, const std::string& what) {
    std::string text = given.is_held ? "`.ic v(" : "`.nodeset v(";
    return text.append(given.line->text((*given.line)->node)).append(")`: ") + what;
}

} // namespace

// The lines of the top level that name a subckt: each instance of it takes their voltages. The
// values are computed once, at the top level.
void Elaborator::read_named_voltages() {
    for (const bool is_held : {true, false}) {
        for (const auto* line : voltage_lines(netlist_.top, top().active.branches, is_held)) {
            const NodeVoltage& written = **line;
            if (!written.subckt.is_set()) continue;
            StartVoltage given{line, kGround, 0, is_held};
            const EvalResult value = top().scope.eval(value_ref(*line->file, written.value));
            if (value.ok) {
                given.value = value.value;
                named_voltages_[subckt_key(line->text(written.subckt))].voltages.push_back(given);
            } else {
                circuit_problem(Kind::StartVoltage, true, line->file, written.node,
                                message(given, value.error.message()));
            }
        }
    }
}

void Elaborator::voltage_problem(const StartVoltage& given, bool is_error,
                                 const std::string& what) {
    statement_problem(Kind::StartVoltage, is_error, given.line->file, (*given.line)->node,
                      message(given, what));
}

// The voltages of the level that ends: those of its lines, then those of the lines of the top
// level that name its subckt.
void Elaborator::start_voltages() {
    const PathLevel& level = path().back();
    for (const bool is_held : {true, false}) {
        for (const auto* line : voltage_lines(*level.level, *level.branches, is_held)) {
            const NodeVoltage& written = **line;
            StartVoltage given{line, kGround, 0, is_held};
            if (written.subckt.is_set()) {
                if (level.def != nullptr) {
                    voltage_problem(given, false, "HSPICE reads `subckt=` at the top level only");
                }
                continue;
            }
            const EvalResult value = scope().eval(value_ref(*line->file, written.value));
            if (value.ok) {
                given.value = value.value;
                start_voltage(given);
            } else {
                voltage_problem(given, true, value.error.message());
            }
        }
    }
    if (named_voltages_.empty() || level.def == nullptr) return;
    const auto named = named_voltages_.find(subckt_key(level.def->name()));
    if (named == named_voltages_.end()) return;
    named->second.has_instance = true;
    for (const StartVoltage& given : named->second.voltages) start_voltage(given);
}

// The line makes no node: it names one that another line uses, or one of an instance
// (`v(x1.n)`).
void Elaborator::start_voltage(StartVoltage given) {
    Frame& frame = frames_.back();
    const std::string_view name = given.line->text((*given.line)->node);
    node_key(name, key_);
    const auto known = frame.nodes.find(key_);
    const NetKind kind = net_kind(key_, false, globals_);
    PathNode by_path;
    if (known != frame.nodes.end()) {
        given.node = known->second;
    } else if (kind == NetKind::Global) {
        given.node = node(name);
    } else if (find_inner_node(frame, name, by_path)) {
        given.node = by_path.node != kNoId ? by_path.node : node(name);
    } else if (kind != NetKind::Ground) {
        voltage_problem(given, false, "no line of its level uses the node");
        return;
    }
    if (given.node == kGround) {
        voltage_problem(given, false, "the ground has no other voltage");
        return;
    }
    frame.cell.start_voltages.push_back(given);
}

void Elaborator::unused_named_voltages() {
    for (const auto& [subckt, named] : named_voltages_) {
        if (named.has_instance) continue;
        for (const StartVoltage& given : named.voltages) {
            const Item<NodeVoltage>& line = *given.line;
            circuit_problem(Kind::StartVoltage, false, line.file, line->node,
                            message(given, "the circuit has no instance of the subckt `" +
                                               std::string(line.text(line->subckt)) + "`"));
        }
    }
}

} // namespace spice
