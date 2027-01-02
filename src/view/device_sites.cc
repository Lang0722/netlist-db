#include "view/device_sites.h"

#include <algorithm>
#include <functional>
#include <iterator>
#include <map>
#include <numeric>
#include <utility>

#include "view/name_reader.h"
#include "view/results.h"

namespace spice::view {

using query::DevicesOn;
using std::size_t;
using std::string;
using About = Condition::About;
using Numbers = std::vector<std::uint32_t>;

namespace {

// Of the ways to two instances, level by level, and in each level as its lines are: whether
// `above`, and then the call `number`, is before the other
bool is_before(const Numbers& above, std::uint32_t number, const Numbers& other) {
    if (above.size() + 1 != other.size()) return above.size() + 1 < other.size();
    const auto [a, b] = std::mismatch(above.begin(), above.end(), other.begin());
    return a == above.end() ? number < *b : *a < *b;
}

string path_to(const string& above, const Call& call) {
    return above.empty() ? string(call.name()) : above + "." + string(call.name());
}

} // namespace

DeviceSites::DeviceSites(Navigator& in, const std::vector<Condition>& conditions,
                         const std::vector<char>& are_nets, bool is_by_instance)
    : in_(in), conditions_(conditions), are_nets_(are_nets), is_by_instance_(is_by_instance),
      holds_(conditions.size(), 0) {
    for (size_t k = 0; k < conditions_.size(); ++k) {
        const Condition& c = conditions_[k];
        if (c.about != About::Path) continue;
        paths_.push_back({c.is == Condition::Is::Equal, PatternFit(c.value)});
        holds_[k] = 1;
    }
}

// ------------------------------------------------------------------ the nets

std::vector<Site> DeviceSites::find(const string& path, const Starts& starts, const Starts& cells,
                                    FilterNets& nets) {
    const bool is_list = path.empty() && in_.session_.root_kind() == query::RootKind::None;
    std::vector<size_t> named; // the conditions with a net that the level can have
    for (size_t k = 0; k < conditions_.size(); ++k) {
        const string& name = conditions_[k].value;
        if (are_nets_[k] == 0) continue;
        if (is_pattern(name)) {
            nets.open.push_back(name);
        } else if (is_list) {
            nets.unknown.push_back(name);
        } else {
            named.push_back(k);
        }
    }
    if (named.empty()) return all_sites(starts, cells);
    string rest;
    const query::Session& session = in_.signals_at(path, rest);
    return session.with_nets([&](query::Signals& signals) {
        query::SignalQuestion question(signals);
        signal::Place scope = 0;
        query::QueryError error;
        if (question.find_instance(rest, scope, error)) {
            read_nets(question, scope, path, rest, named, nets);
        }
        tables_ = &signals.tables();
        std::vector<Site> sites = all_sites(starts, cells);
        walks_.clear();
        tables_ = nullptr;
        return sites;
    });
}

void DeviceSites::read_nets(query::SignalQuestion& question, signal::Place scope,
                            const string& path, const string& rest,
                            const std::vector<size_t>& named, FilterNets& nets) {
    const auto on = [&](std::vector<query::AskedPin> asked) { // (`has_pins` looks at their names)
        return std::make_unique<DevicesOn>(question, scope, std::move(asked), "", false);
    };
    Walk all;
    std::vector<query::AskedPin> asked;
    for (const size_t k : named) {
        const Condition& c = conditions_[k];
        signal::Net net = 0;
        if (!find_net(question, scope, path, rest, c.value, net)) {
            nets.unknown.push_back(c.value);
            continue;
        }
        holds_[k] = 1;
        const string pin = c.about == About::Net ? string() : c.name;
        if (c.is == Condition::Is::Equal) {
            nets.on.push_back(question.name_of(net));
            all.pins.push_back(pin);
            asked.push_back({net, ""});
        } else {
            nets.not_on.push_back(question.name_of(net));
            walks_.push_back({false, {pin}, on({{net, ""}})});
        }
    }
    if (asked.empty()) return;
    all.on = on(std::move(asked));
    walks_.insert(walks_.begin(), std::move(all));
} // NOLINT(clang-analyzer-cplusplus*): `walks_` owns what `on` has made

// A full name from the top is what it says, and else the level is looked at first, as in all tools
bool DeviceSites::find_net(query::SignalQuestion& question, signal::Place scope, const string& path,
                           const string& rest, const string& name, signal::Net& net) const {
    std::vector<string> notes;
    query::QueryError error;
    Named named;
    string full;
    const bool is_read = NameReader(in_, true).read(name, {path}, named) &&
                         named.what == Named::What::Net && name_from_root(in_, path, named, full);
    return (is_read && question.find_net("", 0, full, net, notes, error)) ||
           question.find_net(rest, scope, name, net, notes, error);
}

// ------------------------------------------------------------- the instances

std::vector<Site> DeviceSites::all_sites(const Starts& starts, const Starts& cells) const {
    std::vector<Site> sites;
    if (is_by_instance_) {
        for (const Navigator::Below& one : starts) {
            Place at;
            State state;
            if (start(one.path, state) && in_.find_place(one.path, at)) {
                add_instances(at, state, sites);
            }
        }
        return sites;
    }
    if (!walks_.empty() || !paths_.empty()) return alike(starts);
    for (const Navigator::Below& one : cells)
        sites.push_back({one.path, one.copies, false, {}, {}});
    return sites;
}

bool DeviceSites::start(const string& path, State& state) const {
    for (const Walk& walk : walks_) state.spots.emplace_back(walk.on->start());
    for (const PathCondition& one : paths_) {
        PatternFit& fit = state.paths.emplace_back(one.fit);
        fit.add(path);
        if (one.is_wanted && !fit.can_fit()) return false;
    }
    return true;
}

bool DeviceSites::enter(const State& above, const string& path, const Call& call,
                        std::uint32_t line, State& state) const {
    for (size_t k = 0; k < walks_.size(); ++k) {
        Spot below;
        const bool has_some = above.spots[k].has_value() &&
                              walks_[k].on->enter(*above.spots[k], line, nullptr, below);
        if (!has_some && walks_[k].is_wanted) return false;
        state.spots.push_back(has_some ? std::optional(std::move(below)) : std::nullopt);
    }
    for (size_t k = 0; k < paths_.size(); ++k) {
        PatternFit& fit = state.paths.emplace_back(above.paths[k]);
        if (!path.empty()) fit.add(".");
        fit.add(call.name());
        if (paths_[k].is_wanted && !fit.can_fit()) return false;
    }
    return true;
}

DeviceSites::Key DeviceSites::key_of(const State& state, CellId cell) const {
    Key key = {cell};
    for (size_t k = 0; k < walks_.size(); ++k) {
        key.push_back(state.spots[k].has_value() ? 1 : 0);
        if (!state.spots[k].has_value()) continue;
        const Key own = walks_[k].on->key_of(*state.spots[k]);
        key.insert(key.end(), own.begin(), own.end());
    }
    for (const PatternFit& fit : state.paths) fit.add_key(key);
    return key;
}

Numbers DeviceSites::blocks_in(const State& state, const Cell& cell) const {
    const auto devices = static_cast<std::uint32_t>(device_count(cell));
    Numbers calls;
    if (!walks_.empty() && walks_.front().is_wanted) {
        for (const std::uint32_t line : walks_.front().on->lines_near(*state.spots.front())) {
            if (line >= devices) calls.push_back(line - devices);
        }
    } else {
        calls.resize(cell.calls.size());
        std::iota(calls.begin(), calls.end(), 0u);
    }
    const auto is_device = [&](std::uint32_t number) {
        return !is_block(in_.devices_.kind_of(cell.calls[number]));
    };
    calls.erase(std::remove_if(calls.begin(), calls.end(), is_device), calls.end());
    return calls;
}

// Of the instances that are alike one, the first
std::vector<Site> DeviceSites::alike(const Starts& starts) const {
    struct Group {
        State state;
        const Cell* cell;
        string path;
        Numbers way; // the numbers of the calls that lead to it, behind that of the start
        Count copies = 1;
    };
    // A cell has a greater number than those that it calls: so the callers come first
    std::map<Key, Group, std::greater<>> open;
    for (size_t k = 0; k < starts.size(); ++k) {
        State state;
        if (!start(starts[k].path, state)) continue;
        Key key = key_of(state, starts[k].cell);
        open.emplace(std::move(key), Group{std::move(state),
                                           &in_.circuit_.cells[starts[k].cell],
                                           starts[k].path,
                                           {static_cast<std::uint32_t>(k)},
                                           1});
    }
    std::vector<std::pair<Numbers, Site>> all;
    while (!open.empty()) {
        const Group group = std::move(open.begin()->second);
        open.erase(open.begin());
        const auto devices = static_cast<std::uint32_t>(device_count(*group.cell));
        for (const std::uint32_t number : blocks_in(group.state, *group.cell)) {
            const Call& call = group.cell->calls[number];
            State state;
            if (!enter(group.state, group.path, call, devices + number, state)) continue;
            Key key = key_of(state, call.cell);
            const auto known = open.find(key);
            if (known != open.end()) {
                Group& same = known->second;
                same.copies = add_counts(same.copies, group.copies);
                if (!is_before(group.way, number, same.way)) continue;
                same.way = group.way, same.way.push_back(number);
                same.path = path_to(group.path, call);
                continue;
            }
            Group below{std::move(state), &in_.circuit_.cells[call.cell], path_to(group.path, call),
                        group.way, group.copies};
            below.way.push_back(number);
            open.emplace(std::move(key), std::move(below));
        }
        Site site{group.path, group.copies, false, {}, {}};
        if (has_devices(group.state, *group.cell, site)) {
            all.emplace_back(group.way, std::move(site));
        }
    }
    std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) {
        return a.first.size() != b.first.size() ? a.first.size() < b.first.size()
                                                : a.first < b.first;
    });
    std::vector<Site> sites;
    for (auto& [way, site] : all) sites.push_back(std::move(site));
    return sites;
}

// Each one that the listing has, from `at` on
void DeviceSites::add_instances(Place& at, const State& state, std::vector<Site>& sites) const {
    if (in_.results_->number_of(at) == Results::kNone) return;
    Site site{at.path, 1, false, {}, {}};
    if (has_devices(state, *at.cell, site)) sites.push_back(std::move(site));
    const Cell& cell = *at.cell;
    const auto devices = static_cast<std::uint32_t>(device_count(cell));
    const size_t length = at.path.size();
    for (const std::uint32_t number : blocks_in(state, cell)) {
        const Call& call = cell.calls[number];
        State below;
        if (!enter(state, at.path, call, devices + number, below)) continue;
        at.way.push_back(&call);
        at.cell = &in_.circuit_.cells[call.cell];
        at.path = path_to(at.path, call);
        add_instances(at, below, sites);
        at.way.pop_back();
        at.cell = &cell;
        at.path.resize(length);
    }
}

// --------------------------------------------------------------- the devices

bool DeviceSites::has_devices(const State& state, const Cell& cell, Site& site) const {
    for (size_t k = 0; k < paths_.size(); ++k) {
        if (state.paths[k].fits() != paths_[k].is_wanted) return false;
    }
    for (size_t k = 0; k < walks_.size(); ++k) {
        if (!state.spots[k].has_value()) continue;
        Numbers parts = parts_on(walks_[k], *state.spots[k], cell);
        if (walks_[k].is_wanted) {
            if (parts.empty()) return false;
            site.has_parts = true;
            site.parts = std::move(parts);
            continue;
        }
        Numbers all;
        std::set_union(site.others.begin(), site.others.end(), parts.begin(), parts.end(),
                       std::back_inserter(all));
        site.others = std::move(all);
    }
    return true;
}

Numbers DeviceSites::parts_on(const Walk& walk, const Spot& spot, const Cell& cell) const {
    const size_t devices = device_count(cell);
    Numbers parts;
    for (const std::uint32_t line : walk.on->lines_near(spot)) {
        // (a resistor that is a wire of the net is no part on it)
        const bool is_part = line < devices
                                 ? !walk.is_wanted || !tables_->is_wire(spot.cell, line)
                                 : !is_block(in_.devices_.kind_of(cell.calls[line - devices]));
        if (is_part && walk.on->is_on(spot, line, nullptr) && has_pins(walk, spot, cell, line)) {
            parts.push_back(line);
        }
    }
    return parts;
}

// Whether the pins that the filter names are on the nets, by the names that they have in the tools
bool DeviceSites::has_pins(const Walk& walk, const Spot& spot, const Cell& cell,
                           std::uint32_t line) const {
    const auto is_any = [](const string& pin) { return pin.empty(); };
    if (std::all_of(walk.pins.begin(), walk.pins.end(), is_any)) return true;
    const size_t devices = device_count(cell);
    const Call* call = line < devices ? nullptr : &cell.calls[line - devices];
    const ElementLine& element = call != nullptr ? *call->line : *device_at(cell, line).line;
    const std::string_view kind =
        call != nullptr ? in_.devices_.kind_of(*call) : in_.devices_.kind_of(device_at(cell, line));
    const SubcktDef* callee = call != nullptr ? in_.circuit_.cells[call->cell].def : nullptr;
    // (in the circuit of the signals a node can have another number)
    const Cell& same = tables_->circuit().cells[spot.cell];
    const std::vector<NodeId>& nodes =
        call != nullptr ? same.calls[line - devices].nodes : device_at(same, line).nodes;
    for (size_t net = 0; net < walk.pins.size(); ++net) {
        const std::vector<NodeId>& on = spot.nodes[net];
        bool has = is_any(walk.pins[net]);
        for (size_t pin = 0; pin < nodes.size() && !has; ++pin) {
            const NodeId node = tables_->net_of(spot.cell, nodes[pin]);
            has = std::find(on.begin(), on.end(), node) != on.end() &&
                  Navigator::is_pin(element, kind, pin, nodes.size(), callee, walk.pins[net]);
        }
        if (!has) return false;
    }
    return true;
}

} // namespace spice::view
