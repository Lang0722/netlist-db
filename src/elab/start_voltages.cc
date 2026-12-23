// The `.ic` and `.nodeset` lines: the voltages that they give the nodes of a cell. The rules are
// those that the decks `ic_*` and `nodeset_*` of scripts/hspice_kit/analyses measured.
#include <string>
#include <string_view>
#include <vector>

#include "elab/elaborator.h"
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

const char* command(const StartVoltage& given) { return given.is_held ? "ic" : "nodeset"; }

// The start of a message: "`.ic v(n)`: "
std::string of(const StartVoltage& given) {
    std::string text = std::string("`.") + command(given) + " v(";
    return text.append(given.line->text((*given.line)->node)).append(")`: ");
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
                circuit_problem(true, "", of(given) + value.error.message());
            }
        }
    }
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
                    add_problem(false, command(given),
                                of(given) + "HSPICE reads `subckt=` at the top level only");
                }
                continue;
            }
            const EvalResult value = scope().eval(value_ref(*line->file, written.value));
            if (value.ok) {
                given.value = value.value;
                start_voltage(given);
            } else {
                add_problem(true, command(given), of(given) + value.error.message());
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
    } else if (find_inner_node(frame.cell, call_names(frame), name, by_path)) {
        given.node = by_path.node != kNoId ? by_path.node : node(name);
    } else if (kind != NetKind::Ground) {
        add_problem(false, command(given), of(given) + "no line of its level uses the node");
        return;
    }
    if (given.node == kGround) {
        add_problem(false, command(given), of(given) + "the ground has no other voltage");
        return;
    }
    frame.cell.start_voltages.push_back(given);
}

void Elaborator::unused_named_voltages() {
    for (const auto& [subckt, named] : named_voltages_) {
        if (named.has_instance) continue;
        for (const StartVoltage& given : named.voltages) {
            circuit_problem(false, "",
                            of(given) + "the circuit has no instance of the subckt `" +
                                std::string(given.line->text((*given.line)->subckt)) + "`");
        }
    }
}

} // namespace spice
