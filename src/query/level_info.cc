#include "query/level_info.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include "elab/circuit_names.h"
#include "elab/element_values.h"
#include "query/device_row.h"
#include "query/patterns.h"
#include "query/show.h"
#include "query/signals.h"
#include "query/values.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace spice::query {

namespace {

using signal::Does;
using signal::Place;
using signal::PortRole;
using std::size_t;
using std::string;
using std::string_view;

// A level with more names is not folded: each of its lines is a row.
constexpr size_t kMostNames = 8'000'000;

const char* role_name(PortRole role) {
    switch (role) {
    case PortRole::In: return "in";
    case PortRole::Out: return "out";
    case PortRole::Both: return "inout";
    case PortRole::Supply: return "supply";
    case PortRole::Unused: return "unused";
    }
    return "";
}

// The pins of the same role, each group in the order of the cell
class Groups {
  public:
    void add(PortRole role, string pin, string net) {
        pins_[static_cast<size_t>(role)].emplace_back(std::move(pin), std::move(net));
    }

    std::vector<PinGroup> take() {
        std::vector<PinGroup> groups;
        for (const PortRole role : {PortRole::In, PortRole::Out, PortRole::Both, PortRole::Supply,
                                    PortRole::Unused}) {
            const std::vector<NamePair>& pins = pins_[static_cast<size_t>(role)];
            if (!pins.empty()) groups.push_back(PinGroup{role_name(role), pair_patterns(pins)});
        }
        return groups;
    }

  private:
    std::vector<NamePair> pins_[5]; // by role
};

// ------------------------------------------------------------ the values of a line

using Values = std::vector<DeviceValue>;

void add_number(Values& values, string_view name, double number) {
    DeviceValue value;
    value.name = ascii_lower(name);
    value.is_number = std::isfinite(number); // (`R1 a b infinity`)
    value.number = value.is_number ? number : 0;
    if (!value.is_number) value.text = "infinity";
    set_value(values, std::move(value));
}

void add_text(Values& values, string_view name, string text) {
    set_value(values, DeviceValue{ascii_lower(name), false, 0, std::move(text), {}});
}

// The width, the length and the fingers as the line of a transistor can have them. An M line has them
// computed (add_own).
bool is_width_or_length(string_view name) {
    return is_one_of(name, {"w", "wr", "wf", "wt", "wtot", "width", "l", "lr", "lg", "length", "nf", "nr",
                            "ng", "fingers", "multi", "mult"});
}

// What a transistor has beside its width and its length to say how large it is. A PDK gives it many
// more numbers, of its layout.
bool is_size(string_view name) {
    return is_one_of(name, {"nfin", "nfins", "fins", "area", "areae", "areab", "areac"});
}

void add_own(const Device&, Values&) {}
void add_own(const PassiveDevice& d, Values& values) {
    if (d.has_value) add_number(values, d.name().substr(0, 1), d.value);
}
void add_own(const SourceDevice& d, Values& values) {
    add_number(values, "dc", d.dc);
    if (d.has_ac) add_number(values, "ac", d.ac_mag);
    if (d.function.empty()) return;
    string text;
    for (const double value : d.function_values) {
        text += (text.empty() ? "" : " ") + exact_text(value);
    }
    add_text(values, d.function, std::move(text));
}
void add_own(const MosfetDevice& d, Values& values) {
    if (d.w > 0) add_number(values, "w", d.w); // (0: it cannot be computed)
    if (d.l > 0) add_number(values, "l", d.l);
    if (d.nf != 1) add_number(values, "nf", d.nf);
}
void add_own(const ControlledSourceDevice& d, Values& values) {
    if (d.form == ControlledSourceDevice::Form::Linear && !d.values.empty()) {
        add_number(values, "gain", d.values.front());
    } else {
        add_text(values, "form", form_name(d.form));
    }
}
void add_own(const MutualInductorDevice& d, Values& values) {
    if (d.model == kNoId) add_number(values, "k", d.coupling);
}

// -------------------------------------------------------------- the lines of a level

class Lines {
  public:
    Lines(SignalQuestion& question, Place at)
        : q_(question), signals_(question.signals()), at_(at), id_(q_.flat().cell_id(at)),
          cell_(q_.flat().cell(at)), table_(q_.flat().table(at)) {
        for (std::uint32_t line = 0; line < table_.kinds.size(); ++line) {
            if (is_net(line)) {
                const signal::Wires& wires = signals_.tables().wires(call_at(line).cell);
                resistors_ += wires.resistors;
                capacitors_ += wires.capacitors;
            } else if (is_parasitic(line)) {
                ++(signals_.tables().is_wire(id_, line) ? resistors_ : capacitors_);
            } else {
                lines_.push_back(line);
                names_ += 1 + 2 * nodes_of(line).size();
            }
        }
        // The largest first: what the deck does not have can be anything.
        std::stable_sort(lines_.begin(), lines_.end(), [this](std::uint32_t a, std::uint32_t b) {
            return size_of(a) > size_of(b);
        });
    }

    size_t size() const { return lines_.size(); }

    bool page(const Page& page, LevelInfo& answer, QueryError& error) {
        answer.wire_resistors = resistors_;
        answer.wire_capacitors = capacitors_;
        answer.all_lines = lines_.size();
        answer.kinds = kinds();
        PageRange range;
        if (names_ > kMostNames) {
            if (!page_range(lines_.size(), page, range, error)) return false;
            answer.lines = paged<LevelLine>(range, page);
            for (size_t k = range.first; k < range.last; ++k) {
                answer.lines.items.push_back(row_of(lines_[k]));
            }
            return true;
        }
        std::vector<PatternRow> texts;
        texts.reserve(lines_.size());
        for (const std::uint32_t line : lines_) texts.push_back(texts_of(row_of(line)));
        const std::vector<Pattern> patterns = patterns_of(texts);
        if (!page_range(patterns.size(), page, range, error)) return false;
        answer.lines = paged<LevelLine>(range, page);
        for (size_t k = range.first; k < range.last; ++k) {
            const Pattern& pattern = patterns[k];
            answer.lines.items.push_back(with_texts(row_of(lines_[pattern.first]), pattern));
        }
        return true;
    }

  private:
    bool is_call(std::uint32_t line) const { return line >= table_.devices; }
    const Call& call_at(std::uint32_t line) const { return cell_.calls[line - table_.devices]; }
    bool is_cell(std::uint32_t line) const { return table_.kinds[line].does == Does::Cell; }

    const std::vector<NodeId>& nodes_of(std::uint32_t line) const {
        return is_call(line) ? call_at(line).nodes : device_at(cell_, line).nodes;
    }

    // What an extraction wrote of the wires: the instance of a cell that has those of a net, or a
    // device
    bool is_net(std::uint32_t line) const {
        return is_call(line) && signals_.tables().wires(call_at(line).cell).is_net;
    }
    bool is_parasitic(std::uint32_t line) const {
        const signal::CellTables& tables = signals_.tables();
        return tables.is_stray(id_, line) ||
               (tables.wires(id_).resistors > 0 && tables.is_wire(id_, line));
    }

    Count transistors(std::uint32_t line) const {
        if (is_cell(line)) return signals_.tables()[call_at(line).cell].transistors;
        return table_.kinds[line].does == Does::Switch ? 1 : 0;
    }
    Count size_of(std::uint32_t line) const {
        const bool is_unknown = table_.kinds[line].does == Does::Unknown &&
                                table_.kinds[line].line == RecordKind::SubcktCall;
        return is_unknown ? kCountOverflow : transistors(line);
    }

    // How many lines there are of each cell and model
    std::vector<LevelKind> kinds() const {
        // By numbers first: the cell of an instance, or the model and the kind of a device
        std::unordered_map<std::uint64_t, std::pair<std::uint32_t, size_t>> counts;
        for (const std::uint32_t line : lines_) {
            std::uint64_t what = 0;
            if (is_call(line)) {
                what = std::uint64_t{call_at(line).cell} << 32 | 1;
            } else {
                const Device& device = device_at(cell_, line);
                const auto letter = static_cast<unsigned char>(ascii_lower(device.name().front()));
                what = std::uint64_t{device.model} << 32 | std::uint64_t{letter} << 1;
            }
            ++counts.try_emplace(what, line, 0).first->second.second;
        }
        std::vector<std::pair<std::uint32_t, size_t>> lines; // the first line of each, in order
        for (const auto& [what, count] : counts) lines.push_back(count);
        std::sort(lines.begin(), lines.end());
        std::vector<LevelKind> kinds;
        // Cells of one subckt with other values, and the bins of a model, are one kind.
        std::unordered_map<string, size_t> known;
        for (const auto& [line, count] : lines) {
            LevelKind made;
            if (!is_cell(line)) made.kind = signals_.kind_of(id_, line);
            made.model = signals_.model_of(id_, line);
            made.transistors = is_cell(line) ? transistors(line) : 0;
            const string key =
                made.kind + '\n' + made.model + '\n' + std::to_string(made.transistors);
            const auto [place, is_new] = known.try_emplace(key, kinds.size());
            if (is_new) kinds.push_back(std::move(made));
            kinds[place->second].count += count;
        }
        std::stable_sort(kinds.begin(), kinds.end(), [](const LevelKind& a, const LevelKind& b) {
            const auto size = [](const LevelKind& k) {
                return multiply_counts(k.transistors, k.count);
            };
            return size(a) != size(b) ? size(a) > size(b) : a.count > b.count;
        });
        return kinds;
    }

    LevelLine row_of(std::uint32_t line) {
        LevelLine row;
        row.name = signals_.line_name(id_, line);
        row.model = signals_.model_of(id_, line);
        const std::vector<NodeId>& nodes = nodes_of(line);
        if (is_cell(line)) {
            row.transistors = transistors(line);
            const Cell& called = signals_.circuit().cells[call_at(line).cell];
            const std::vector<PortRole>& roles = signals_.port_roles().of(call_at(line).cell);
            Groups groups;
            for (size_t k = 0; k < nodes.size(); ++k) {
                groups.add(roles[k], signals_.shown(port_name_at(called, k)),
                           q_.local_name(at_, nodes[k]));
            }
            row.pins = groups.take();
            add_written(line, row.params);
        } else {
            row.kind = signals_.kind_of(id_, line);
            std::vector<NamePair> pins;
            for (std::uint32_t k = 0; k < nodes.size(); ++k) {
                pins.emplace_back(signals_.pin_name(id_, line, k), q_.local_name(at_, nodes[k]));
            }
            if (!pins.empty()) row.pins.push_back(PinGroup{"pins", pair_patterns(pins)});
            add_sizes(line, row.params);
        }
        return row;
    }

    // The parameters of an X line as they are written there, and its multiplier
    void add_written(std::uint32_t line, Values& values) const {
        const ElementLine& written_line = *call_at(line).line;
        for (const KeyValue& param : written_line.subckt_call().params) {
            const string_view name = written_line.text(param.key);
            if (is_one_of(name, {"m"})) continue;
            add_text(values, name, written(*written_line.file, param.value.text()));
        }
        if (call_at(line).m != 1) add_number(values, "m", call_at(line).m);
    }

    void add_sizes(std::uint32_t line, Values& values) const {
        if (!is_call(line)) {
            const bool is_known = table_.kinds[line].does != Does::Unknown;
            with_device(cell_, line, [&](const auto& device) {
                add_values(device, is_known, 1, values);
            });
        } else if (table_.kinds[line].does != Does::Switch) {
            add_written(line, values);
        } else { // of the transistor in the subckt
            add_inner(call_at(line).cell, call_at(line).m, values);
        }
    }

    void add_inner(CellId id, double m, Values& values) const {
        const signal::CellTable& table = signals_.tables()[id];
        const Cell& cell = signals_.circuit().cells[id];
        const auto is_switch = [](const signal::DeviceKind& k) { return k.does == Does::Switch; };
        const auto first = std::find_if(table.kinds.begin(), table.kinds.end(), is_switch);
        const auto line = static_cast<std::uint32_t>(first - table.kinds.begin());
        if (line >= table.devices) {
            const Call& call = cell.calls[line - table.devices];
            add_inner(call.cell, m * call.m, values);
            return;
        }
        with_device(cell, line, [&](const auto& device) { add_values(device, true, m, values); });
    }

    // `is_known`: what the device is; then its value and its size are enough
    template <class T>
    void add_values(const T& device, bool is_known, double m, Values& values) const {
        add_own(device, values);
        const bool is_transistor = device.nodes.size() >= 3 && is_known;
        for (const Param& param : device.params) {
            const bool is_wanted = !is_transistor || is_size(param.name) ||
                                   (!std::is_same_v<T, MosfetDevice> &&
                                    is_width_or_length(param.name));
            if (is_one_of(param.name, {"m"}) || !is_wanted) continue;
            if (is_list_name(param.name)) {
                add_to_list(values, param.name, param.value);
            } else {
                add_number(values, param.name, param.value);
            }
        }
        for (const Expression& e : device.expressions) add_text(values, e.name, e.text);
        if (device.m * m != 1) add_number(values, "m", device.m * m);
    }

    PatternRow texts_of(LevelLine row) {
        PatternRow made;
        string kind = row.kind + '\n' + row.model + '\n' + std::to_string(row.transistors);
        made.texts.push_back(std::move(row.name));
        for (PinGroup& group : row.pins) {
            kind += '\n' + group.role + std::to_string(group.pins.size());
            for (auto& [pin, net] : group.pins) {
                made.texts.push_back(std::move(pin));
                made.texts.push_back(std::move(net));
            }
        }
        for (const DeviceValue& value : row.params) {
            kind += '\n' + value.name + '=' +
                    (value.is_number ? exp_text(value.number) : value.text);
            for (const double number : value.list) kind += ' ' + exp_text(number);
        }
        made.kind = kinds_.try_emplace(std::move(kind), kinds_.size()).first->second;
        return made;
    }

    static LevelLine with_texts(LevelLine row, const Pattern& pattern) {
        size_t k = 0;
        row.name = pattern.texts[k++];
        for (PinGroup& group : row.pins) {
            for (auto& [pin, net] : group.pins) {
                pin = pattern.texts[k++];
                net = pattern.texts[k++];
            }
        }
        row.range = pattern.range;
        row.count = pattern.count;
        return row;
    }

    SignalQuestion& q_;
    Signals& signals_;
    const Place at_;
    const CellId id_;
    const Cell& cell_;
    const signal::CellTable& table_;
    std::vector<std::uint32_t> lines_; // without the parasitic ones, in the order of the answer
    size_t names_ = 0;                 // of these lines and their pins
    size_t resistors_ = 0;             // the parasitic ones
    size_t capacitors_ = 0;
    std::unordered_map<string, size_t> kinds_; // of the rows that can become one
};

// The ports of the instance, with the nets outside as the lines there name them
std::vector<PinGroup> ports_of(SignalQuestion& q, Place at) {
    Signals& signals = q.signals();
    const CellId id = q.flat().cell_id(at);
    const std::vector<PortNode> ports = signals.tables().ports(id);
    const std::vector<PortRole>& roles = signals.port_roles().of(id);
    Groups groups;
    for (size_t k = 0; k < ports.size(); ++k) {
        const string name = signals.shown(ports[k].name);
        const NodeId node = ports[k].node; // (none of a root that is a subckt: nothing is on it)
        groups.add(roles[k], name, node != kNoId ? q.outer_name(at, node) : name);
    }
    return groups.take();
}

// The nets of the instance with a device on them that are no port: as its lines name them
size_t own_nets(SignalQuestion& q, Place at) {
    const Signals& signals = q.signals();
    const CellId id = q.flat().cell_id(at);
    const Cell& cell = signals.circuit().cells[id];
    const signal::CellTables& tables = signals.tables();
    const size_t first = tables.shared() + cell.ports;
    std::vector<bool> is_port(cell.nodes.size(), false);
    for (const PortNode& port : tables.ports(id)) {
        if (port.node != kNoId && port.node >= first) is_port[port.node - first] = true;
    }
    const bool has_pieces = tables.wires(id).has_pieces;
    size_t count = 0;
    for (size_t k = 0; k < cell.nodes.size(); ++k) {
        const auto node = static_cast<NodeId>(first + k);
        const NodeId net = tables.net_of(id, node);
        if (is_port[k] || (has_pieces && net != node)) continue;
        if (tables[id].pins.has(net)) ++count;
    }
    return count;
}

} // namespace

bool level_info(const Session& session, string_view path, const Page& page, LevelInfo& answer,
                QueryError& error) {
    return session.with_signals([&](Signals& signals) {
        SignalQuestion q(signals);
        Place at = 0;
        if (!q.find_instance(path, at, error)) return false;
        answer = LevelInfo{};
        answer.path = q.path_of(at);
        answer.cell = def_name(q.flat().cell(at).def);
        answer.transistors = q.flat().table(at).transistors;
        answer.nets = own_nets(q, at);
        answer.ports = ports_of(q, at);
        answer.caveats = signals.caveats();
        append(answer.caveats, value_caveats(signals.circuit()));
        return Lines(q, at).page(page, answer, error);
    });
}

} // namespace spice::query
