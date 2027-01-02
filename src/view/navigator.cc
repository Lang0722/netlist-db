#include "view/navigator.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <numeric>
#include <set>
#include <type_traits>
#include <unordered_set>

#include "query/element.h"
#include "query/show.h"
#include "spice/netlist.h"
#include "text/chars.h"
#include "view/device_values.h"
#include "view/file_lines.h"
#include "view/parameters.h"
#include "view/results.h"

namespace spice::view {

using namespace query;
using std::size_t;
using std::string;
using std::string_view;

namespace {

// What each port of each cell reaches in it. SPICE has no pin directions, but a CDL export
// has them in a comment (`*.PININFO A:I Y:O`). Without one, a port that only reaches gates is
// an input, as is one of a transistor that is a diode (a bias current). A port between a PMOS
// and an NMOS is an output, unless both lie side by side (the two halves of a switch). A port
// on the bulk of a transistor is a supply, unless another one of the same type, with its own
// bulk elsewhere, has its drain there: then it is the output of a follower in its own well.
enum Reach : unsigned {
    kGatePin = 1,
    kChannel = 2,
    kOther = 4,
    kDriven = 8,
    kDiode = 16,
    kInput = 32,
    kOutput = 64,
    kBoth = 128, // as the comment says
    kWellN = 256,
    kWellP = 512,
    kDrainN = 1024,
    kDrainP = 2048
};

} // namespace

// `/proj/work/../common/cells.sp`, as an include line makes it, by its usual name. Where `work` is
// a link to another disk, `..` is not the folder that it looks like: then the real path.
const string& Navigator::usual_path(const string& path) const {
    namespace fs = std::filesystem;
    const auto [place, is_new] = usual_paths_.emplace(path, "");
    if (!is_new) return place->second;
    const fs::path usual = fs::path(path).lexically_normal();
    std::error_code failed;
    const bool is_same = fs::equivalent(usual, path, failed);
    const fs::path real = is_same ? usual : fs::canonical(path, failed);
    return place->second = failed ? usual.string() : real.string();
}

string error_text(string_view what) {
    JsonWriter out;
    out.begin_object();
    out.string("error", what);
    out.end_object();
    return out.take();
}

Navigator::Navigator(const Session& session)
    : session_(session), circuit_(session.circuit()), names_(circuit_), devices_(circuit_) {
    // A cell comes after those that it calls, so one pass has the totals
    for (const Cell& cell : circuit_.cells) {
        Count n = 0;
        size_t blocks = 0;
        devices_.for_each_part(
            cell, [&](const ElementLine&, const std::vector<NodeId>&, string_view kind) {
                if (is_transistor(kind)) {
                    n = add_counts(n, 1);
                } else if (is_block(kind)) {
                    ++blocks;
                }
            });
        for (const Call& call : cell.calls) {
            if (!is_transistor(devices_.kind_of(call))) n = add_counts(n, below_[call.cell]);
        }
        below_.push_back(n);
        blocks_.push_back(blocks);
        copies_.push_back(cell.copies);
        reach_.push_back(reach_of(cell));
    }
    if (session.root_kind() == RootKind::None) {
        find_tops();
        read_global_comments();
    }
    find_definitions();
}

Navigator::~Navigator() = default;

// ------------------------------------------------------------ places and names

void Navigator::find_tops() {
    std::unordered_set<const SubcktDef*> called;
    for (const Cell& cell : circuit_.cells) {
        for (const Call& call : cell.calls) called.insert(circuit_.cells[call.cell].def);
    }
    std::unordered_map<string, size_t> places; // of a name in `tops_`
    for (CellId k = 0; k < circuit_.cells.size(); ++k) {
        const SubcktDef* def = circuit_.cells[k].def;
        if (def == nullptr || called.count(def) != 0) continue;
        const auto [place, is_new] = places.emplace(ascii_lower(def_name(def)), tops_.size());
        if (is_new) {
            tops_.push_back(k);
        } else {
            tops_[place->second] = k; // defined twice: the last one counts
        }
    }
    // One copy of each top cell, and what is in them, from the callers down
    for (CellId k : tops_) copies_[k] = 1;
    for (size_t k = circuit_.cells.size(); k-- > 0;) {
        for (const Call& call : circuit_.cells[k].calls) {
            copies_[call.cell] = add_counts(copies_[call.cell], copies_[k]);
        }
    }
}

// The first instance of each cell: level by level, in the largest top cell that has the cell. Then
// the cells that nothing uses, below those that no other one of them calls.
void Navigator::find_definitions() {
    std::vector<string> paths(circuit_.cells.size());
    std::vector<bool> is_known(circuit_.cells.size());
    std::vector<CellId> found;
    auto add = [&](CellId cell, string path) {
        if (is_known[cell]) return;
        is_known[cell] = true;
        paths[cell] = std::move(path);
        found.push_back(cell);
    };
    size_t next = 0;
    auto add_below = [&] {
        for (; next < found.size(); ++next) { // (`add` makes it longer)
            const string above = paths[found[next]].empty() ? "" : paths[found[next]] + ".";
            for (const Call& call : circuit_.cells[found[next]].calls) {
                add(call.cell, above + string(call.name()));
            }
        }
    };
    if (session_.root_kind() != RootKind::None) {
        add(id_of(*circuit_.root().cell), "");
        add_below();
    }
    std::vector<CellId> by_size = tops_;
    std::stable_sort(by_size.begin(), by_size.end(),
                     [&](CellId a, CellId b) { return below_[a] > below_[b]; });
    for (CellId k : by_size) {
        add(k, def_name(circuit_.cells[k].def));
        add_below();
    }
    const size_t used = found.size();
    std::unordered_set<const SubcktDef*> called;
    for (CellId k = 0; k < circuit_.cells.size(); ++k) {
        for (const Call& call : circuit_.cells[k].calls) {
            if (!is_known[k]) called.insert(circuit_.cells[call.cell].def);
        }
    }
    std::unordered_set<const SubcktDef*> placed; // (it can have more cells, with other parameters)
    std::unordered_set<string> names;
    for (size_t k = 0; k < used; ++k) {
        placed.insert(circuit_.cells[found[k]].def);
        names.insert(ascii_lower(name_of(circuit_.cells[found[k]])));
    }
    for (const bool is_called : {false, true}) {
        for (CellId k = 0; k < circuit_.cells.size(); ++k) {
            const SubcktDef* def = circuit_.cells[k].def;
            if (is_known[k] || def == nullptr || placed.count(def) != 0 ||
                (!is_called && called.count(def) != 0)) {
                continue;
            }
            string name = def_name(def); // (the same one can be defined inside of several cells)
            for (size_t n = 2; !names.insert(ascii_lower(name)).second; ++n) {
                name = def_name(def) + "#" + std::to_string(n);
            }
            loose_.emplace("(" + ascii_lower(name) + ")", k);
            const size_t first = found.size();
            add(k, "(" + name + ")");
            add_below();
            for (size_t n = first; n < found.size(); ++n) {
                placed.insert(circuit_.cells[found[n]].def);
            }
        }
    }
    for (CellId k = 0; k < circuit_.cells.size(); ++k) {
        if (!is_known[k]) found.push_back(k); // (its definition has a path)
    }

    std::unordered_map<const SubcktDef*, size_t> places;
    definition_of_.resize(circuit_.cells.size());
    for (size_t k = 0; k < found.size(); ++k) {
        const CellId cell = found[k];
        const auto [place, is_new] = places.emplace(circuit_.cells[cell].def, definitions_.size());
        if (is_new) definitions_.push_back(Definition{cell, paths[cell], k < used, 0});
        definition_of_[cell] = place->second;
        Definition& all = definitions_[place->second];
        all.copies = add_counts(all.copies, copies_[cell]);
    }
}

string Navigator::name_of(const Cell& cell) const {
    return cell.def == nullptr ? "" : def_name(cell.def);
}

bool Navigator::find_place(string_view path, Place& at) {
    if (!path.empty() && path[0] == '(') {
        const size_t end = std::min(path.find(')'), path.size() - 1);
        const auto one = loose_.find(ascii_lower(path.substr(0, end + 1)));
        if (one == loose_.end()) return false;
        at.start = one->second;
        at.top = definitions_[definition_of_[at.start]].path;
        path.remove_prefix(std::min(path.size(), end + 2));
    } else if (session_.root_kind() != RootKind::None) {
        at.start = id_of(*circuit_.root().cell);
    } else {
        // (a name can hold a `.` itself)
        const auto top = std::find_if(tops_.begin(), tops_.end(), [&](CellId k) {
            const string name = def_name(circuit_.cells[k].def);
            return equals_ignore_case(path.substr(0, name.size()), name) &&
                   (path.size() == name.size() || path[name.size()] == '.');
        });
        if (top == tops_.end()) return false;
        at.start = *top;
        at.top = def_name(circuit_.cells[*top].def);
        path.remove_prefix(std::min(path.size(), at.top.size() + 1));
    }
    if (!names_.find_instance(at.start, path, at.way)) return false;
    at.cell = &cell_at(at.start, at.way);
    at.path = at.top;
    for (const Call* call : at.way) at.path += (at.path.empty() ? "" : ".") + string(call->name());
    return true;
}

// The net that `node`, of the cell at the end of `way`, is in the end: a port is the net above it
Net Navigator::home_of(CellId start, Way way, NodeId node) const {
    const size_t shared = circuit_.shared_nodes.size();
    while (node != kNoId && node >= shared) {
        const Cell* cell = &cell_at(start, way);
        const size_t k = node - shared;
        if (k < cell->ports) {
            node = way.back()->nodes[k];
            way.pop_back();
            continue;
        }
        if (k >= cell->ports + cell->nodes.size()) { // `V1 Xb.vreg 0 1`: a net in an instance below
            FlatNode place = cell->inner_nodes[k - cell->ports - cell->nodes.size()];
            while (place >= cell->nodes.size()) {
                const Call& call = cell->call_with(place, &Call::first_node);
                way.push_back(&call);
                place -= call.first_node;
                cell = &circuit_.cells[call.cell];
            }
            node = static_cast<NodeId>(shared + cell->ports + place);
        }
        return Net{std::move(way), node};
    }
    return Net{{}, node};
}

// The path behind the top cell that it starts with
static string without_top(const Place& at) {
    return at.top.empty() ? at.path : at.path.substr(std::min(at.path.size(), at.top.size() + 1));
}

bool Navigator::have_one_root(string_view path, string_view other, string& rest) {
    Place one, two;
    if (!find_place(path, one) || !find_place(other, two) || one.start != two.start) return false;
    rest = without_top(two);
    return true;
}

const query::Session& Navigator::signals_at(string_view path, string& rest) {
    Place at;
    rest = path;
    if (!find_place(path, at)) return session_;
    rest = without_top(at);
    if (at.top.empty() && comment_globals_.empty()) return session_;
    const SubcktDef* def = at.top.empty() ? session_.root() : circuit_.cells[at.start].def;
    if (rooted_ == nullptr || rooted_->root() != def) {
        rooted_ = nullptr; // (the circuit of a chip is large: one at a time)
        rooted_ = session_.rooted_at({def, at.top, comment_globals_});
    }
    return *rooted_;
}

string Navigator::full_name(CellId start, const Net& net) const {
    string name;
    if (global_of(cell_at(start, net.way), net.node) != kNoGlobal) {
        return net_name(cell_at(start, net.way), net.node);
    }
    for (const Call* call : net.way) name += string(call->name()) + ".";
    return name + net_name(cell_at(start, net.way), net.node);
}

string_view Navigator::port_name(const Cell& cell, size_t k) const {
    if (!cell.port_names.empty()) return cell.port_names[k];
    return text_of(cell.def->file->text, cell.def->def->ports[k]);
}

string Navigator::net_name(const Cell& cell, NodeId node) const {
    const size_t shared = circuit_.shared_nodes.size();
    if (node == kNoId) return "?";
    if (node < shared) return string(circuit_.shared_nodes[node]);
    const size_t k = node - shared;
    if (k < cell.ports) return string(port_name(cell, k));
    if (k < cell.ports + cell.nodes.size()) return string(cell.nodes[k - cell.ports]);
    return full_name(id_of(cell), home_of(id_of(cell), {}, node));
}

// The nodes in `cell` at its ports. Those of a top cell are own nodes of it, by the names
// that its lines give them, and kNoId when none does.
std::vector<NodeId> Navigator::port_nodes(const Cell& cell) const {
    const size_t shared = circuit_.shared_nodes.size();
    std::vector<NodeId> nodes;
    for (size_t k = 0; k < cell.ports; ++k) nodes.push_back(static_cast<NodeId>(shared + k));
    if (cell.def == nullptr || cell.ports != 0) return nodes;
    nodes.assign(cell.def->def->ports.size(), kNoId);
    std::unordered_map<string, size_t> ports;
    for (size_t k = 0; k < nodes.size(); ++k) ports.emplace(name_key(port_name(cell, k)), k);
    auto look = [&](const auto& names, size_t first) {
        for (size_t k = 0; k < names.size(); ++k) {
            const auto port = ports.find(name_key(names[k]));
            if (port != ports.end()) nodes[port->second] = static_cast<NodeId>(first + k);
        }
    };
    look(circuit_.shared_nodes, 0);
    look(cell.nodes, shared);
    return nodes;
}

// --------------------------------------------------------------------- devices

// (The X line of a device whose cell is in the PDK has no names for its pins, but it has their
// order)
string Navigator::pin_name(const ElementLine& line, string_view kind, size_t pin, size_t pins,
                           const SubcktDef* callee) {
    const string_view usual = usual_pin(kind, pin);
    return callee == nullptr && line.kind() == RecordKind::SubcktCall && !usual.empty()
               ? string(usual)
               : pin_role(line, pin, pins, callee);
}

bool Navigator::is_pin(const ElementLine& line, string_view kind, size_t pin, size_t pins,
                       const SubcktDef* callee, string_view name) {
    return equals_ignore_case(usual_pin(kind, pin), name) ||
           equals_ignore_case(pin_name(line, kind, pin, pins, callee), name);
}

// ------------------------------------------------------ directions of the ports

// (the cells that `cell` calls come before it, so theirs is known)
std::vector<unsigned> Navigator::reach_in(const Cell& cell, const Lines* only) const {
    std::vector<unsigned> all(circuit_.shared_nodes.size() + cell.ports + cell.nodes.size());
    auto add = [&](NodeId node, unsigned bits) {
        if (node < all.size()) all[node] |= bits; // (not kNoId, nor a node of an instance)
    };
    // The other ends of the first channel at each node, of an NMOS and of a PMOS
    std::vector<NodeId> ends[2] = {std::vector<NodeId>(all.size(), kNoId),
                                   std::vector<NodeId>(all.size(), kNoId)};
    auto add_mosfet = [&](const std::vector<NodeId>& nodes, bool is_p) {
        for (size_t k = 0; k < nodes.size(); ++k) {
            if (k <= kBulk) {
                add(nodes[k], k == kGate   ? kGatePin
                              : k != kBulk ? kChannel
                              // (after it: the wells around it)
                              : is_p ? kWellP
                                     : kWellN);
            }
        }
        const bool is_tied = nodes.size() <= kBulk || nodes[kDrain] == nodes[kBulk];
        if (!is_tied && nodes[kDrain] != nodes[kSource]) {
            add(nodes[kDrain], is_p ? kDrainP : kDrainN);
        }
        for (const size_t k : {kDrain, kSource}) {
            const NodeId node = nodes[k], other = nodes[k == kDrain ? kSource : kDrain];
            if (node == nodes[kGate]) add(node, kDiode);
            if (node >= all.size() || node == other) continue;
            if (ends[is_p][node] == kNoId) ends[is_p][node] = other;
            if (ends[!is_p][node] != kNoId && ends[!is_p][node] != other) add(node, kDriven);
        }
    };
    for_each_list(cell, [&](const auto& list) {
        for (const auto& d : list) {
            if (only != nullptr && only->count(d.line) == 0) continue;
            const string_view kind = devices_.kind_of(d);
            if (is_transistor(kind) && d.nodes.size() > kSource) {
                add_mosfet(d.nodes, kind == "pmos");
            } else {
                for (NodeId node : d.nodes) add(node, kOther);
            }
        }
    });
    for (const Call& call : cell.calls) {
        if (only != nullptr && only->count(call.line) == 0) continue;
        const string_view kind = devices_.kind_of(call);
        if (is_transistor(kind)) {
            add_mosfet(call.nodes, kind == "pmos");
        } else {
            for (size_t k = 0; k < call.nodes.size(); ++k) {
                add(call.nodes[k], reach_[call.cell][k] & ~(kInput | kOutput | kBoth));
            }
        }
        for (size_t k = 0; k < call.nodes.size(); ++k) {
            if (reach_[call.cell][k] & kOutput) add(call.nodes[k], kDriven);
        }
    }
    return all;
}

std::vector<unsigned> Navigator::reach_of(const Cell& cell) const {
    const std::vector<unsigned> all = reach_in(cell);
    std::vector<unsigned> ports;
    for (NodeId node : port_nodes(cell)) ports.push_back(node < all.size() ? all[node] : 0);
    if (cell.def != nullptr) add_written(cell, ports);
    return ports;
}

// What the comments below a `.subckt` line say of its ports: `*.PININFO A:I Y:O VDD:B`
void Navigator::add_written(const Cell& cell, std::vector<unsigned>& ports) const {
    const string_view text = cell.def->file->text;
    size_t at = cell.def->def->name.start;
    std::unordered_map<string, unsigned> written;
    bool is_info = false;
    while ((at = text.find('\n', at)) != string_view::npos) {
        string_view line = text.substr(at + 1, text.find('\n', at + 1) - at - 1);
        ++at;
        if (line.empty() || line[0] == '+' || line == "\r") continue; // the ports go on
        if (line[0] != '*') break;
        const string start = ascii_lower(line.substr(0, 10));
        is_info = start == "*.pininfo " || (is_info && start.compare(0, 3, "*.+") == 0);
        if (!is_info) continue;
        line.remove_prefix(line[2] == '+' ? 3 : 10);
        while (!line.empty()) {
            const size_t end = std::min(line.find_first_of(" \t\r"), line.size());
            const string_view word = line.substr(0, end);
            line.remove_prefix(std::min(end + 1, line.size()));
            if (word.size() < 3 || word[word.size() - 2] != ':') continue;
            const char way = word.back() | 32;
            written[name_key(word.substr(0, word.size() - 2))] = way == 'i'   ? kInput
                                                                 : way == 'o' ? kOutput
                                                                              : kBoth;
        }
    }
    if (written.empty()) return;
    for (size_t k = 0; k < ports.size(); ++k) {
        const auto one = written.find(name_key(port_name(cell, k)));
        if (one != written.end()) ports[k] |= one->second;
    }
}

const char* Navigator::direction(unsigned reach) {
    const bool is_n = (reach & (kWellN | kDrainN)) == kWellN,
               is_p = (reach & (kWellP | kDrainP)) == kWellP;
    if ((is_n || is_p) && !(reach & kOutput)) return "supply";
    if (reach & (kInput | kOutput)) return reach & kInput ? "in" : "out";
    if (reach & (kWellN | kWellP)) return "out";
    if (reach & kBoth) return "inout";
    if (reach & kDriven) return "out";
    if (reach & kChannel) return reach & kDiode ? "in" : "inout";
    return reach & kGatePin ? "in" : "";
}

char Navigator::bulks_of(unsigned reach) {
    const unsigned wells = reach & (kWellN | kWellP);
    return wells == kWellN ? 'n' : wells == kWellP ? 'p' : 0;
}

// -------------------------------------------------------------- a level as JSON

void Navigator::write_place(JsonWriter& out, const SourceFile* file, std::uint32_t line) const {
    const Loc loc = session_.loc(file, line);
    out.string("file", usual_path(loc.file));
    out.number("line", loc.line);
}

void Navigator::write_element(JsonWriter& out, const Cell& cell, const ElementLine& line,
                              string_view kind, const std::vector<NodeId>& nodes,
                              const SubcktDef* callee, const std::vector<unsigned>* ways) const {
    out.string("name", line.name());
    out.string("kind", kind_name(line.kind(), line.name()));
    const Loc loc = session_.loc(line.file, line.name_span().line);
    const SourceFile* home =
        cell.def != nullptr ? cell.def->file : session_.deck().files.front().get();
    if (line.file != home && line.file->path != home->path) {
        out.string("file", usual_path(loc.file)); // an included one
    }
    out.number("line", loc.line);
    out.key("pins");
    out.begin_array();
    for (size_t k = 0; k < nodes.size(); ++k) {
        out.begin_array();
        out.string(pin_name(line, kind, k, nodes.size(), callee));
        out.string(net_name(cell, nodes[k]));
        if (ways != nullptr) out.string(direction((*ways)[k]));
        out.end_array();
    }
    out.end_array();
}

// The parameters of an X line, as written
void Navigator::write_params(JsonWriter& out, const ElementLine& line) const {
    out.begin_object();
    for (const KeyValue& p : line.subckt_call().params) {
        out.string(line.text(p.key), string(line.text(p.value.text())));
    }
    out.end_object();
}

// What those are that are formulas, `"calculated": {"w": 8e-7}`, if there are some. (With
// `parhier=global` a number can be another one, too)
void Navigator::write_calculated(JsonWriter& out, const std::vector<Parameters::Value>& all) {
    const auto is_calculated = [](const Parameters::Value& one) {
        return one.number.ok && !one.is_plain;
    };
    if (std::none_of(all.begin(), all.end(), is_calculated)) return;
    out.key("calculated");
    out.begin_object();
    for (const Parameters::Value& one : all) {
        if (is_calculated(one)) out.real(one.name, one.number.value);
    }
    out.end_object();
}

// The values of a device: its parameters, and what stands on its line without a name
template <class D>
void Navigator::write_values(JsonWriter& out, const Cell& cell, const D& device) const {
    out.key("params");
    out.begin_object();
    for_each_value(device, [&](string_view name, auto value) {
        if constexpr (std::is_same_v<decltype(value), double>) {
            out.real(name, value);
        } else {
            out.string(name, value);
        }
    });
    out.end_object();

    if constexpr (std::is_same_v<D, SourceDevice>) {
        if (!device.function.empty()) {
            // The function of time: its name, how many arguments it has, the first ones of them (a
            // word is a text: the bits `b0101` of a `pat`), and the two values between which it
            // goes
            static constexpr size_t kMost = 24;
            const std::vector<double>& values = device.function_values;
            const auto& written = device.line->source().func_args;
            out.string("wave", device.function);
            out.number("numbers", values.size());
            out.key("values");
            out.begin_array();
            for (size_t k = 0; k < values.size() && k < kMost; ++k) {
                if (std::isnan(values[k]) && k < written.size()) {
                    out.string(device.line->text(written[k].text()));
                } else {
                    out.real(values[k]);
                }
            }
            out.end_array();
            const string name = ascii_lower(device.function);
            double from = HUGE_VAL, to = -HUGE_VAL;
            if ((name == "pulse" || name == "pu" || name == "exp" || name == "lfsr") &&
                values.size() > 1) {
                from = values[0], to = values[1];
            }
            if (name == "pat" && values.size() > 1) from = values[1], to = values[0];
            const size_t first = name == "pl" ? 0
                                 : name == "pwl" || name == "pwlz"
                                     // (a `pl` has the value before the time)
                                     ? 1
                                     : values.size();
            for (size_t k = first; k < values.size(); k += 2) {
                if (values[k] < from) from = values[k];
                if (values[k] > to) to = values[k];
            }
            if (std::isfinite(from) && std::isfinite(to)) {
                out.key("range");
                out.begin_array();
                out.real(from);
                out.real(to);
                out.end_array();
            }
        }
    }
    if constexpr (std::is_same_v<D, ControlledSourceDevice>) {
        if (device.form != ControlledSourceDevice::Form::Linear) {
            out.string("form", form_name(device.form));
        }
        if (!device.sources.empty()) {
            out.key("controls");
            out.begin_array();
            for (std::uint32_t k : device.sources) {
                if (k < cell.voltage_sources.size()) out.string(cell.voltage_sources[k].name());
            }
            out.end_array();
        }
    }
    if constexpr (std::is_same_v<D, MutualInductorDevice>) {
        out.key("controls");
        out.begin_array();
        for (FlatInductor place : device.inductors) {
            if (place == kNoInductor) continue;
            string name;
            const Cell* at = &cell;
            while (place >= at->inductors.size()) { // `K1 X1.L1 X2.L1 0.5`: in an instance below
                const Call& call = at->call_with(place, &Call::first_inductor);
                name += string(call.name()) + ".";
                place -= call.first_inductor;
                at = &circuit_.cells[call.cell];
            }
            out.string(name + string(at->inductors[place].name()));
        }
        out.end_array();
    }
}

string Navigator::children(string_view path, size_t most) {
    if (path.empty() && session_.root_kind() == RootKind::None) return top_cells();
    Place at;
    if (!find_place(path, at)) return error_text("no instance has this path");
    JsonWriter out;
    out.begin_object();
    const Cell& cell = *at.cell;
    const CellId id = id_of(cell);
    out.string("path", at.path);
    if (!at.top.empty()) out.string("top", at.top);
    out.string("cell", name_of(cell));
    if (cell.def != nullptr) {
        write_place(out, cell.def->file, cell.def->def->name.line);
        out.number("end", last_line(*cell.def));
    }
    out.number("definition", definition_of_[id]);
    out.number("copies", copies_[id]);
    out.number("mosfets", below_[id]);
    const size_t count = device_count(cell) + cell.calls.size();
    const bool is_whole = count <= most;
    out.number("count", count);
    out.number("blocks", blocks_[id]);
    if (!at.way.empty() && !at.way.back()->line->subckt_call().params.empty()) {
        out.key("passed"); // to this instance
        write_params(out, *at.way.back()->line);
    }
    write_defaults(out, cell);
    Parameters parameters(session_, circuit_, at);
    write_calculated(out, parameters.own());
    out.key("globals"); // the nets of all levels
    out.begin_array();
    for (string_view name : circuit_.shared_nodes) out.string(name);
    for (const string& name : comment_globals_) out.string(name);
    out.end_array();
    out.key("ports");
    out.begin_array();
    const std::vector<NodeId> ports = port_nodes(cell);
    for (size_t k = 0; k < ports.size(); ++k) {
        out.begin_array();
        // (of a top cell as its lines write it: the elements have that name)
        out.string(ports[k] == kNoId ? string(port_name(cell, k)) : net_name(cell, ports[k]));
        out.string(at.way.empty() ? "" : full_name(at.start, home_of(at.start, at.way, ports[k])));
        out.string(direction(reach_[id][k]));
        out.end_array();
    }
    out.end_array();
    const std::uint32_t number = results_ == nullptr ? Results::kNone : results_->number_of(at);
    out.key("elements");
    out.begin_array();
    size_t written = 0;
    write_elements(out, cell, parameters, number, true, [&](const ElementLine&, string_view kind) {
        return is_whole || (is_block(kind) && written++ < most);
    });
    out.end_array();
    if (is_whole) {
        out.key("matches"); // the transistors that have to match
        write_matches(out, cell);
    }
    if (results_ != nullptr) {
        out.key("volts"); // of the nets; `null`: the simulation does not have this instance
        if (number == Results::kNone) {
            out.null();
        } else {
            write_volts(out, cell, number, is_whole ? all_nodes(cell) : std::vector<NodeId>());
        }
    }
    if (number != Results::kNone) {
        if (results_->copies(number) != 1) {
            out.real("sum_of", results_->copies(number)); // so many instances have the currents
        }
        if (!at.way.empty()) { // the currents into its own pins
            const Call& call = *at.way.back();
            at.way.pop_back();
            at.cell = &circuit_.cells[at.way.empty() ? at.start : at.way.back()->cell];
            results_->write_block(out, results_->number_of(at), call);
        } else if (!at.top.empty()) {
            results_->write_flow(out, number, 1);
        }
    }
    out.end_object();
    return out.take();
}

// That of its `.ends`
std::uint32_t Navigator::last_line(const SubcktDef& def) const {
    const string_view text = def.file->text;
    const Span all = def.def->text;
    const size_t end = all.start + trim_end(text.substr(all.start, all.len)).size();
    return session_.loc(def.file, all.line + breaks_in(text, all.start, end)).line;
}

string Navigator::element(string_view path, string_view name) {
    Place at;
    if (!find_place(path, at)) return error_text("no instance has this path");
    const std::uint32_t number = results_ == nullptr ? Results::kNone : results_->number_of(at);
    const ElementLine* found = nullptr;
    JsonWriter out;
    out.begin_object();
    out.key("element");
    Parameters parameters(session_, circuit_, at);
    write_elements(out, *at.cell, parameters, number, true,
                   [&](const ElementLine& line, string_view) {
                       if (found != nullptr || !equals_ignore_case(line.name(), name)) return false;
                       found = &line;
                       return true;
                   });
    if (found == nullptr) return error_text("this level has no such element");
    if (number != Results::kNone) {
        out.key("volts");
        devices_.for_each_part(
            *at.cell, [&](const ElementLine& line, const std::vector<NodeId>& nodes, string_view) {
                if (&line == found) write_volts(out, *at.cell, number, nodes);
            });
    }
    out.end_object();
    return out.take();
}

void Navigator::write_defaults(JsonWriter& out, const Cell& cell) const {
    if (cell.def == nullptr || cell.def->def->params.empty()) return;
    out.key("defaults"); // of its parameters
    out.begin_object();
    for (const KeyValue& p : cell.def->def->params) {
        out.string(text_of(cell.def->file->text, p.key),
                   string(text_of(cell.def->file->text, p.value.text())));
    }
    out.end_object();
}

std::vector<NodeId> Navigator::all_nodes(const Cell& cell) const {
    std::vector<NodeId> nodes(circuit_.shared_nodes.size() + cell.ports + cell.nodes.size() +
                              cell.inner_nodes.size());
    std::iota(nodes.begin(), nodes.end(), NodeId{0});
    return nodes;
}

void Navigator::write_volts(JsonWriter& out, const Cell& cell, std::uint32_t at,
                            const std::vector<NodeId>& nodes) const {
    out.begin_object();
    for (NodeId node : nodes) {
        const double volts = results_->volts(at, node);
        if (!std::isnan(volts)) out.real(net_name(cell, node), volts);
    }
    out.end_object();
}

string Navigator::results(const string& file) {
    checks_ = {};
    if (file.empty()) return results_.reset(), "{}";
    auto results = std::make_unique<Results>(*this);
    string fault;
    if (!results->read(file, fault)) return error_text(fault); // (the ones that are open stay)
    results_ = std::move(results);
    return results_->summary();
}

string Navigator::point(size_t number) {
    checks_ = {};
    string fault;
    if (results_ == nullptr) return error_text("No simulation is open.");
    return results_->open(number, fault) ? results_->summary() : error_text(fault);
}

string Navigator::open_results() const { return results_ == nullptr ? "{}" : results_->summary(); }

void Navigator::write_elements(JsonWriter& out, const Cell& cell, Parameters& parameters,
                               std::uint32_t at, bool are_all, const IsWanted& is_wanted) const {
    size_t part = device_count(cell);
    for (const Call& call : cell.calls) {
        const size_t number = part++;
        const Cell& callee = circuit_.cells[call.cell];
        const string_view kind = devices_.kind_of(call);
        if (!is_wanted(*call.line, kind)) continue;
        out.begin_object();
        write_element(out, cell, *call.line, kind, call.nodes, callee.def, &reach_[call.cell]);
        out.string("cell", def_name(callee.def));
        out.number("definition", definition_of_[call.cell]);
        if (!kind.empty()) out.string("device", kind);
        out.number("mosfets", below_[call.cell]);
        out.number("inside", blocks_[call.cell]);
        out.number("parts", callee.calls.size() + device_count(callee));
        if (!call.line->subckt_call().params.empty()) {
            out.key("given");
            write_params(out, *call.line);
            write_calculated(out, parameters.given(call));
        }
        if (at == Results::kNone) {
        } else if (kind.empty()) {
            results_->write_block(out, at, call);
        } else {
            results_->write_part(out, at, number, are_all);
        }
        out.end_object();
    }
    part = 0;
    for_each_list(cell, [&](const auto& list) {
        for (const auto& device : list) {
            const size_t number = part++;
            const string_view kind = devices_.kind_of(device);
            if (!is_wanted(*device.line, kind)) continue;
            out.begin_object();
            write_element(out, cell, *device.line, kind, device.nodes, nullptr, nullptr);
            if (device.line->kind() == RecordKind::SubcktCall && !is_block(kind)) {
                out.string("device", kind);
            }
            if (is_transistor(kind) || kind == "npn" || kind == "pnp") {
                out.string("polarity", kind[0] == 'p' ? "p" : "n");
            }
            if (device.model != kNoId) {
                const spice::ModelCard& card =
                    circuit_.models[device.model]; // (the queries have another one)
                // (what the netlist writes; the simulator takes one bin of it, by the size)
                const string_view name =
                    card.card == nullptr ? string_view(card.name) : without_bin(card.name);
                out.string("model", name);
                if (name.size() < card.name.size()) {
                    out.string("bin", string_view(card.name).substr(name.size() + 1));
                }
            }
            if constexpr (std::is_same_v<std::decay_t<decltype(device)>, BlackBox>) {
                // The netlist has a cell of this name, and the block cannot be one
                if (device.def != nullptr && is_block(kind)) {
                    const bool has_pins = device.def->def->ports.size() == device.nodes.size();
                    out.string("unfit", has_pins ? "loop" : "pins");
                }
            }
            write_values(out, cell, device);
            if (at != Results::kNone) results_->write_part(out, at, number, are_all);
            out.end_object();
        }
    });
}

// The top level of a netlist of definitions alone
string Navigator::top_cells() const {
    JsonWriter out;
    out.begin_object();
    out.string("path", "");
    out.boolean("definitions", true);
    Count mosfets = 0;
    for (CellId k : tops_) mosfets = add_counts(mosfets, below_[k]);
    out.number("copies", 1);
    out.number("mosfets", mosfets);
    out.number("count", tops_.size());
    out.number("blocks", tops_.size());
    out.key("ports");
    out.begin_array();
    out.end_array();
    out.key("elements");
    out.begin_array();
    for (CellId k : tops_) {
        const Cell& cell = circuit_.cells[k];
        out.begin_object();
        out.string("name", def_name(cell.def));
        out.string("kind", "instance");
        out.string("cell", def_name(cell.def));
        out.number("definition", definition_of_[k]);
        out.number("mosfets", below_[k]);
        out.number("inside", blocks_[k]);
        out.end_object();
    }
    out.end_array();
    out.end_object();
    return out.take();
}

std::vector<string> Navigator::file_paths() const {
    std::set<string> paths; // (a file of `.lib` sections is read once for each)
    for (const auto& file : session_.deck().files) paths.insert(file->path);
    std::vector<string> usual;
    for (const string& path : paths) usual.push_back(usual_path(path));
    return usual;
}

string Navigator::files() const {
    JsonWriter out;
    out.begin_array();
    for (const string& path : file_paths()) out.string(path);
    out.end_array();
    return out.take();
}

// Each cell once, also those that nothing uses
string Navigator::cells() const {
    JsonWriter out;
    out.begin_array();
    for (const Definition& one : definitions_) {
        const Cell& cell = circuit_.cells[one.cell];
        if (cell.def == nullptr) continue;
        out.begin_object();
        out.string("cell", def_name(cell.def));
        out.number("copies", one.copies);
        out.number("mosfets", below_[one.cell]);
        out.string("first", one.path);
        if (const string_view kind = devices_.kind_of(cell); !kind.empty()) {
            out.string("device", kind);
        }
        if (cell.def->file->path != session_.deck().files.front()->path) {
            out.string("file", usual_path(cell.def->file->path)); // an included one
        }
        out.end_object();
    }
    out.end_array();
    return out.take();
}

string Navigator::ports() const {
    JsonWriter out;
    out.begin_array();
    for (const Definition& one : definitions_) {
        const Cell& cell = circuit_.cells[one.cell];
        if (cell.def == nullptr) continue;
        out.begin_object();
        out.string("cell", def_name(cell.def));
        out.key("ports");
        out.begin_array();
        const std::vector<unsigned>& ways = reach_[one.cell];
        for (size_t k = 0; k < ways.size(); ++k) {
            out.begin_array();
            out.string(port_name(cell, k));
            out.string(direction(ways[k]));
            out.end_array();
        }
        out.end_array();
        write_defaults(out, cell);
        out.end_object();
    }
    out.end_array();
    return out.take();
}

// The level `here`, if it shows this cell; else the instance that is nearest to it, in it or in the
// levels above it; else the first one of all
string Navigator::nearest(size_t definition, string_view here) {
    Place at;
    if (!find_place(here, at)) return definitions_[definition].path;
    struct Step {
        CellId cell;
        size_t from;
        const Call* call;
    };
    // level by level, each cell once: one that was looked at has none in it
    std::vector<Step> steps;
    std::vector<bool> is_seen(circuit_.cells.size());
    for (size_t depth = at.way.size() + 1; depth-- > 0;) {
        const size_t first = steps.size();
        const CellId start = depth == 0 ? at.start : at.way[depth - 1]->cell;
        is_seen[start] = true;
        steps.push_back({start, first, nullptr});
        for (size_t k = first; k < steps.size(); ++k) {
            if (definition_of_[steps[k].cell] != definition) {
                for (const Call& call : circuit_.cells[steps[k].cell].calls) {
                    if (is_seen[call.cell]) continue;
                    is_seen[call.cell] = true;
                    steps.push_back({call.cell, k, &call});
                }
                continue;
            }
            string path;
            for (size_t n = k; n != first; n = steps[n].from) {
                path = "." + string(steps[n].call->name()) + path;
            }
            for (size_t n = depth; n-- > 0;) path = "." + string(at.way[n]->name()) + path;
            return at.top + (at.top.empty() ? path.substr(std::min<size_t>(1, path.size())) : path);
        }
    }
    return definitions_[definition].path;
}

string Navigator::cell(string_view name, string_view file, std::uint32_t line, string_view here,
                       string_view wanted) {
    size_t best = definitions_.size();
    string element;
    const auto distance = [line](const Loc& loc) {
        return std::max(loc.line, line) - std::min(loc.line, line);
    };
    if (!name.empty()) {
        // (the text can have been changed since it was read: so the place only tells cells of the
        // same name apart. One that is defined in a cell has a longer name here)
        std::pair<std::uint32_t, bool> fit; // how near it is, and whether it is used
        for (size_t d = 0; d < definitions_.size(); ++d) {
            const SubcktDef* def = circuit_.cells[definitions_[d].cell].def;
            if (def == nullptr || (!equals_ignore_case(def->name(), name) &&
                                   !equals_ignore_case(def_name(def), name))) {
                continue;
            }
            const Loc loc = session_.loc(def->file, def->def->name.line);
            const std::pair<std::uint32_t, bool> f{
                usual_path(loc.file) == file ? ~distance(loc) : 0, definitions_[d].is_used};
            if (best == definitions_.size() || f > fit) best = d, fit = f;
        }
    } else {
        std::uint32_t off = wanted.empty() ? 1 : ~0u; // it is less than so many lines away
        for (size_t d = 0; d < definitions_.size() && off > 0; ++d) {
            const Cell& cell = circuit_.cells[definitions_[d].cell];
            if (!wanted.empty() && cell.def != nullptr &&
                usual_path(session_.loc(cell.def->file, cell.def->def->name.line).file) == file) {
                continue; // (the text would say so)
            }
            devices_.for_each_part(
                cell, [&](const ElementLine& part, const std::vector<NodeId>&, string_view) {
                    if (wanted.empty() ? off == 0 || part.name_span().line > line
                                       : !equals_ignore_case(part.name(), wanted)) {
                        return;
                    }
                    const Loc loc = session_.loc(part.file, part.name_span().line);
                    if (distance(loc) < off && usual_path(loc.file) == file) {
                        best = d, off = distance(loc), element = part.name();
                    }
                });
        }
    }
    if (best == definitions_.size()) {
        return error_text(name.empty() ? "no element starts in this line"
                                       : "the netlist has no cell of this name");
    }
    const Definition& one = definitions_[best];
    const SubcktDef* def = circuit_.cells[one.cell].def;
    JsonWriter out;
    out.begin_object();
    out.string("path", nearest(best, here));
    out.number("copies", one.copies);
    if (!element.empty()) out.string("element", element);
    if (def != nullptr) write_place(out, def->file, def->def->name.line);
    out.end_object();
    return out.take();
}

// The cells that hold an instance of a definition, with the instances in them
string Navigator::uses(size_t definition, size_t most) const {
    size_t total = 0;
    std::uint64_t copies = 0;
    JsonWriter out;
    out.begin_object();
    out.key("rows");
    out.begin_array();
    for (const Definition& one : definitions_) {
        const Cell& cell = circuit_.cells[one.cell];
        for (const Call& call : cell.calls) {
            if (definition_of_[call.cell] != definition) continue;
            copies = add_counts(copies, one.copies);
            if (total++ >= most) continue;
            out.begin_object();
            out.string("name", call.name());
            out.string("path", one.path);
            out.string("cell", name_of(cell));
            out.number("copies", one.copies);
            out.end_object();
        }
    }
    out.end_array();
    out.number("total", total);
    out.number("copies", copies);
    out.end_object();
    return out.take();
}

} // namespace spice::view
