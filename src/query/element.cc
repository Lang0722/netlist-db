// The element at the end of a path: its nodes, pins, model and values.
#include "query/element.h"

#include <algorithm>

#include "dspf/level_nets.h"
#include "query/other_runs.h"
#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

bool is_tc(string_view name) { return name == "tc1" || name == "tc2"; }

// Names that several values of one line have by design
bool is_repeated(const ElementValue& value) {
    return value.form == ElementValue::Form::Argument || value.name == "point" ||
           value.name == "coefficient";
}

// The value of an R, C or L line is its place `r`, `c` or `l`: the reader
// chose it over the key of its letter (elab/rcl_line.h).
bool is_rcl_value_key(const ElementLine& line, const ElementValue& value) {
    const RecordKind kind = line.kind();
    const char* letter = kind == RecordKind::Resistor    ? "r"
                         : kind == RecordKind::Capacitor ? "c"
                         : kind == RecordKind::Inductor  ? "l"
                                                         : nullptr;
    return letter != nullptr && value.form == ElementValue::Form::Key &&
           equals_ignore_case(value.name, letter);
}

// Of the values of one name, the last one (HSPICE uses it), at the place of
// the first: `r1 1 0 2k 0.004 1e-5 tc1=3e-3` gives r, tc1 = 3e-3, tc2.
void keep_last(const ElementLine& line, std::vector<ElementValue>& values) {
    std::vector<ElementValue> kept;
    for (std::size_t k = 0; k < values.size(); ++k) {
        const ElementValue& value = values[k];
        if (is_rcl_value_key(line, value)) continue;
        if (is_repeated(value)) {
            kept.push_back(value);
            continue;
        }
        auto same = [&](const ElementValue& other) {
            return !is_repeated(other) && !is_rcl_value_key(line, other) &&
                   equals_ignore_case(other.name, value.name);
        };
        const auto first = values.begin() + static_cast<std::ptrdiff_t>(k);
        if (std::any_of(values.begin(), first, same)) continue; // kept at its first place
        // the last value of the name, at the place of the first
        const auto last = std::find_if(values.rbegin(), values.rend(), same);
        kept.push_back(*last);
    }
    values = std::move(kept);
}

std::vector<string> roles_of(const ElementLine& line, std::size_t nodes,
                             const SubcktDef* binds_to) {
    static constexpr const char* kMosfet[] = {"d", "g", "s", "b"};
    static constexpr const char* kBjt[] = {"c", "b", "e", "s"};
    static constexpr const char* kDiode[] = {"p", "n"};
    static constexpr const char* kTwoPins[] = {"1", "2"};
    const char* const* fixed = nullptr;
    std::size_t count = 0;
    switch (line.kind()) {
    case RecordKind::Mosfet: fixed = kMosfet, count = 4; break;
    case RecordKind::Bjt: fixed = kBjt, count = 4; break;
    case RecordKind::Diode: fixed = kDiode, count = 2; break;
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor:
    case RecordKind::VoltageSource:
    case RecordKind::CurrentSource: fixed = kTwoPins, count = 2; break;
    default: break;
    }
    const bool ports = binds_to != nullptr && binds_to->def->ports.size() == nodes;
    std::vector<string> roles;
    for (std::size_t k = 0; k < nodes; ++k) {
        if (k < count) {
            roles.push_back(fixed[k]);
        } else if (line.kind() == RecordKind::Mosfet) {
            roles.push_back("e" + std::to_string(k - 3));
        } else if (ports) {
            roles.push_back(string(text_of(binds_to->file->text, binds_to->def->ports[k])));
        } else {
            roles.push_back("n" + std::to_string(k + 1));
        }
    }
    return roles;
}

} // namespace

void read_element(Readers& readers, const FoundPath& found, PathElement& out) {
    const ElementLine& line = *found.element;
    out.line = &line;
    out.level = found.element_level();
    out.holder = found.steps[out.level].def;
    const auto end = found.levels.begin() + static_cast<std::ptrdiff_t>(out.level) + 1;
    out.path.assign(found.levels.begin(), end);
    for (PathLevel& level : out.path) readers.models.enter(level);
    element_values(line, out.path, readers.cards, readers.models, out.values);
    keep_last(line, out.values.values);
    out.nodes.clear();
    if (line.kind() == RecordKind::Mosfet) {
        const MosLine mos = readers.models.read(line, out.path);
        for (std::size_t k = 0; k < mos.nodes(); ++k) out.nodes.push_back(mos.node(k));
    } else {
        dspf::element_nodes(line, out.nodes);
    }
    out.roles = roles_of(line, out.nodes.size(), found.binds_to);
}

string unread_value(const PathElement& element) {
    const ElementValues& values = element.values;
    if (!values.unread_value.is_set()) return string();
    const ElementLine& line = *element.line;
    const string first = ticked(line.text(values.unread_value)) +
                         " is followed by the model name " + ticked(values.model) + ": HSPICE ";
    if (line.kind() == RecordKind::Resistor) {
        return first + "reads " + ticked(line.text(values.unread_value)) +
               " as a third node and rejects the deck (golden `res_value_model`, "
               "`res_name_model`)";
    }
    return first + "does not read " + ticked(line.text(values.unread_value)) +
           " as the value; it uses a capacitance of 0 and warns (golden `cap_value_model`, "
           "`cap_name_model`)";
}

string value_of_card(Readers& readers, const Session& session, const PathElement& element) {
    const ElementLine& line = *element.line;
    const ElementValues& values = element.values;
    const RecordKind kind = line.kind();
    const bool rcl = kind == RecordKind::Resistor || kind == RecordKind::Capacitor ||
                     kind == RecordKind::Inductor;
    if (!rcl || values.model.empty() || values.unread_value.is_set()) return string();
    for (const ElementValue& value : values.values) {
        if (value.form == ElementValue::Form::Place && !is_tc(value.name)) return string();
    }
    const LineCard card = readers.cards.line_card(element.path, kind, values.model);
    if (card.status != LineCard::Status::Found) return string();
    const Item<Model>& model = *card.card;
    return ticked(values.model) + " is a model (`.model " + string(model.text(model->name)) +
           " " + string(model.text(model->type_text)) + "` at " +
           loc_text(session, model.file, model->name.line) +
           "): the value comes from the model card, which this query does not read "
           "(resolve_model gives the card's parameters)";
}

std::vector<string> element_problems(const FoundPath& found, bool pins) {
    std::vector<string> caveats;
    const ElementLine& line = *found.element;
    if (line.kind() == RecordKind::OtherElement) {
        caveats.push_back("element type not parsed: its node list and its parameters are not "
                          "trusted");
        return caveats;
    }
    if (line.kind() != RecordKind::SubcktCall || found.makes_instance) return caveats;
    const string_view callee = line.text(line.subckt_call().subckt);
    const string listed = pins ? "; its pins are listed as n1, n2, …" : "";
    const SelectError& why = found.not_followed;
    switch (why.kind) {
    case SelectError::Kind::NodeCount:
        caveats.push_back(ticked(line.name()) + " has " + counted(why.count, "node", "nodes") +
                          ", but subckt " + ticked(def_name(found.binds_to)) + " has " +
                          counted(why.ports, "port", "ports") +
                          ": HSPICE rejects the deck (diagnostic `port_count_mismatch`), "
                          "and the line makes no instance" +
                          listed);
        break;
    case SelectError::Kind::Recursive:
        caveats.push_back(ticked(line.name()) + " calls subckt " +
                          ticked(def_name(found.binds_to)) +
                          " inside an instance of it: HSPICE rejects the deck (diagnostic "
                          "`subckt_cycle`), and the line makes no instance");
        break;
    case SelectError::Kind::TooDeep:
        caveats.push_back(ticked(line.name()) + " is below " +
                          std::to_string(kMaxHierarchyDepth) +
                          " levels of instances (diagnostic `hierarchy_too_deep`): the line "
                          "makes no instance");
        break;
    default:
        caveats.push_back("no definition of subckt " + ticked(callee) +
                          " is visible on this path (diagnostic `unresolved_subckt`)" + listed);
        break;
    }
    return caveats;
}

} // namespace spice::query
