// The element at the end of a path: its nodes, pins, model and values.
#include "query/element.h"

#include <unordered_map>
#include <utility>

#include "models/instance_nodes.h"
#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

// Names that several values of one line have by design
bool is_repeated(const ElementValue& value) {
    return value.in_function() || is_list_name(value.name) ||
           (value.form == ElementValue::Form::Place &&
            is_one_of(value.name, {"point", "coefficient", "numerator", "denominator"}));
}

// Of the values of one name, the last one (HSPICE uses it), at the place of
// the first: `r1 1 0 2k 0.004 1e-5 tc1=3e-3` gives r, tc1 = 3e-3, tc2.
void keep_last(std::vector<ElementValue>& values) {
    std::vector<ElementValue> kept;
    std::unordered_map<string, std::size_t> places; // in `kept`, by name in lower case
    for (const ElementValue& value : values) {
        if (!is_repeated(value)) {
            const auto [place, is_new] = places.emplace(ascii_lower(value.name), kept.size());
            if (!is_new) {
                kept[place->second] = value;
                continue;
            }
        }
        kept.push_back(value);
    }
    values = std::move(kept);
}

} // namespace

string pin_role(const ElementLine& line, std::size_t pin, std::size_t nodes,
                const SubcktDef* binds_to) {
    static constexpr const char* kMosfet[] = {"d", "g", "s", "b"};
    static constexpr const char* kBjt[] = {"c", "b", "e", "s"};
    static constexpr const char* kDiode[] = {"p", "n"};
    static constexpr const char* kTwoPins[] = {"1", "2"};
    switch (line.kind()) {
    case RecordKind::Mosfet:
    case RecordKind::Jfet:
        if (pin < 4) return kMosfet[pin];
        return "e" + std::to_string(pin - 3);
    case RecordKind::Bjt:
        if (pin < 4) return kBjt[pin];
        break;
    case RecordKind::Diode:
        if (pin < 2) return kDiode[pin];
        break;
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor:
    case RecordKind::VoltageSource:
    case RecordKind::CurrentSource:
    case RecordKind::Port:
        if (pin < 2) return kTwoPins[pin];
        break;
    case RecordKind::SubcktCall:
        if (binds_to != nullptr && binds_to->def->ports.size() == nodes) {
            return string(text_of(binds_to->file->text, binds_to->def->ports[pin]));
        }
        break;
    default: break;
    }
    return "n" + std::to_string(pin + 1);
}

string no_instance(const string& shown, string_view subckt, const CallError& why) {
    const string calls = shown + " calls subckt " + ticked(subckt);
    const string none = ", and the line makes no instance";
    switch (why.kind) {
    case CallError::Kind::NodeCount:
        return shown + " has " + counted(why.nodes, "node", "nodes") + ", but subckt " +
               ticked(subckt) + " has " + counted(why.ports, "port", "ports") +
               ": HSPICE rejects the deck (diagnostic `port_count_mismatch`)" + none;
    case CallError::Kind::Recursive:
        return calls + " inside an instance of it: HSPICE rejects the deck (diagnostic "
                       "`subckt_cycle`)" +
               none;
    case CallError::Kind::TooDeep:
        return calls + " below " + std::to_string(kMaxHierarchyDepth) +
               " levels of instances (diagnostic `hierarchy_too_deep`)" + none;
    default: break;
    }
    return calls + ", which has no visible definition on this path (diagnostic "
                   "`unresolved_subckt`)" +
           none;
}

string no_instance(const string& shown, const ElementLine& line, const SubcktDef* bound,
                   const CallError& why) {
    return no_instance(
        shown, bound != nullptr ? def_name(bound) : string(line.text(line.subckt_call().subckt)),
        why);
}

void read_element(Readers& readers, const FoundPath& found, PathElement& out) {
    const ElementLine& line = *found.element;
    out.line = &line;
    out.level = found.element_level();
    out.holder = found.steps[out.level].def;
    const auto end = found.levels.begin() + static_cast<std::ptrdiff_t>(out.level) + 1;
    out.path.assign(found.levels.begin(), end);
    for (PathLevel& level : out.path) readers.models.enter(level);
    element_values(line, out.path, readers.models, out.values);
    keep_last(out.values.values);
    out.nodes.clear();
    instance_nodes(line, out.path, readers.models, out.nodes);
    out.roles.clear();
    for (std::size_t k = 0; k < out.nodes.size(); ++k) {
        out.roles.push_back(pin_role(line, k, out.nodes.size(), found.binds_to));
    }
}

bool is_rcl(RecordKind kind) {
    return kind == RecordKind::Resistor || kind == RecordKind::Capacitor ||
           kind == RecordKind::Inductor;
}

const char* value_name(const ElementLine& line) {
    switch (line.kind()) {
    case RecordKind::Resistor: return "r";
    case RecordKind::Capacitor: return "c";
    default: return "l";
    }
}

// `res_value_model`, `res_name_model`, `cap_value_model`, `cap_name_model`
string unread_value(const PathElement& element) {
    const ElementValues& values = element.values;
    if (!values.rcl.model_after_value) return string();
    const ElementLine& line = *element.line;
    const string word = ticked(line.text(values.rcl.value.text()));
    const string first =
        word + " is followed by the model name " + ticked(values.model) + ": HSPICE ";
    if (line.kind() == RecordKind::Resistor) {
        return first + "reads " + word + " as a third node and rejects the deck";
    }
    return first + "does not read " + word +
           " as the value; it uses a capacitance of 0 and warns";
}

string value_of_card(const Session& session, const PathElement& element) {
    const ElementLine& line = *element.line;
    const ElementValues& values = element.values;
    if (!is_rcl(line.kind()) || values.model.empty() || values.rcl.model_after_value) {
        return string();
    }
    for (const ElementValue& value : values.values) {
        if (value.form == ElementValue::Form::Place) return string();
    }
    const LineCard card = line_card(element.path, line, values.model);
    if (card.status != LineCard::Status::Found) return string();
    const Item<Model>& model = *card.card;
    return ticked(values.model) + " is a model (`.model " + string(model.text(model->name)) +
           " " + string(model.text(model->type_text)) + "` at " +
           loc_text(session, model.file, model->name.line) +
           "): the value comes from the model card, which this query does not read "
           "(resolve_model gives the card's parameters)";
}

string instance_problem(const FoundPath& found) {
    const ElementLine& line = *found.element;
    if (line.kind() != RecordKind::SubcktCall || found.makes_instance) return string();
    return no_instance(ticked(line.name()), line, found.binds_to, found.not_followed);
}

} // namespace spice::query
