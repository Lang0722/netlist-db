#include "view/match.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <tuple>
#include <type_traits>
#include <unordered_map>

#include "query/subckts.h"
#include "spice/netlist.h"
#include "text/chars.h"
#include "view/device_values.h"

namespace spice::view {

using namespace query;
using signal::DeviceSize;
using std::size_t;
using std::string;
using std::string_view;

namespace {

bool is_same(double a, double b) {
    return std::fabs(a - b) <= 1e-6 * std::max(std::fabs(a), std::fabs(b));
}

// The size of one transistor. A width or length of 0 is not known
struct Size {
    double length = 0, width = 0, fingers = 1, times = 1;
    bool has_fins = false;
    string text;
};

// Takes a value of a transistor by its name
void take(Size& size, string_view name, double value) {
    switch (signal::size_in(name)) {
    case DeviceSize::Length: size.length = value; break;
    case DeviceSize::Fins: size.width = value, size.has_fins = true; break;
    case DeviceSize::Width:
        if (!size.has_fins && (size.width == 0 || name.size() == 1)) size.width = value;
        break; // (some have more than one)
    case DeviceSize::Fingers: size.fingers = value; break;
    case DeviceSize::Times:
        if (name.size() != 1) size.times *= value;
        break; // (its `m` is known: Device::m)
    default: break;
    }
}

template <class D>
Size size_of(const D& device) {
    Size size;
    for_each_value(device, [&](string_view name, auto value) {
        if constexpr (std::is_same_v<decltype(value), double>) take(size, name, value);
    });
    size.times *= device.m;
    return size;
}
// An X line of a cell that the netlist has: what is a formula on it is a number in the cell
Size size_of(const Call& call, const Cell& cell) {
    Size size;
    const ElementLine& line = *call.line;
    for (const KeyValue& p : line.subckt_call().params) {
        const string_view name = line.text(p.key);
        if (p.value.is_number()) {
            if (equals_ignore_case(name, "m")) {
                size.times *= p.value.as_number();
            } else {
                take(size, name, p.value.as_number());
            }
        } else if (const DeviceSize what = signal::size_in(name); what == DeviceSize::Fingers ||
                                                                  what == DeviceSize::Fins ||
                                                                  what == DeviceSize::Times) {
            size.fingers = 0; // (nobody knows how many)
        }
        size.text += ascii_lower(name) + "=" + ascii_lower(line.text(p.value.text())) + " ";
    }
    if (cell.mosfets.size() == 1) {
        if (size.length == 0) size.length = cell.mosfets[0].l;
        if (size.width == 0) size.width = cell.mosfets[0].w;
    }
    return size;
}

string number(const char* form, double x) {
    char out[40];
    std::snprintf(out, sizeof out, form, x);
    return out;
}
string amount(double x) {
    if (x > 1e-2) return number("%.4g", x); // (the scale is in another file)
    return x < 0.9999995e-6 ? number("%.4g nm", x * 1e9) : number("%.4g µm", x * 1e6);
}

} // namespace

double ratio_of(const Branch& one, const Branch& than) {
    if (!one.text.empty() && one.text == than.text && one.lines.size() == than.lines.size()) {
        return 1;
    }
    if (one.widths == 0 || than.widths == 0) return 0;
    // The width of an M line is that of all fingers. That of a PDK can be that of one: then it is
    // known when the numbers of fingers are the same, or the fingers are as wide
    const bool is_plain = one.lines.front()->kind() == RecordKind::Mosfet &&
                          than.lines.front()->kind() == RecordKind::Mosfet;
    const bool is_alike = one.fingers != 0 && than.fingers != 0 &&
                          (is_same(one.fingers, than.fingers) ||
                           is_same(one.width / one.fingers, than.width / than.fingers));
    return is_plain || is_alike ? one.widths / than.widths : 0;
}

bool is_as_long(const Branch& one, const Branch& other) {
    return one.length == 0 || other.length == 0 || is_same(one.length, other.length);
}

string size_text(const Branch& one) {
    if (one.width == 0) return "";
    string text = one.has_fins ? number("%.4g", one.width) + (one.width == 1 ? " fin" : " fins")
                               : amount(one.width);
    if (one.length != 0) text += " / " + amount(one.length);
    if (const double times = one.widths / one.width; !is_same(times, 1)) {
        text += number(" × %.4g", times);
    }
    return text;
}

std::vector<Match> Navigator::matches_in(const Cell& cell) const {
    std::vector<Match> found;

    // The rail of a net: 'p', 'n', or 0 for a signal
    std::unordered_map<NodeId, char> rails;
    auto rail = [&](NodeId node) {
        const auto [place, is_new] = rails.emplace(node, 0);
        if (is_new) place->second = signal::supply_type(net_name(cell, node));
        return place->second;
    };

    // ---- those in parallel are one branch
    std::vector<Branch> all;
    std::map<std::tuple<char, NodeId, NodeId, NodeId>, size_t> places;
    struct Pins {                                            // on a net
        std::vector<size_t> sources[2], drains[2], gates[2]; // of the NMOS, of the PMOS
        size_t others = 0; // what else a direct current can go through
        std::vector<size_t> bulks;
    };
    std::unordered_map<NodeId, Pins> nets;
    auto add_others = [&](const std::vector<NodeId>& nodes, const DeviceKind& kind) {
        switch (kind.line) {
        case RecordKind::Resistor:
        case RecordKind::Inductor:
        case RecordKind::CurrentSource:
        case RecordKind::VoltageSource:
        case RecordKind::Diode:
            for (size_t k = 0; k < 2 && k < nodes.size(); ++k) ++nets[nodes[k]].others;
            break;
        case RecordKind::Bjt:
            for (NodeId node : nodes) ++nets[node].others;
            break;
        default: break;
        }
    };
    auto add = [&](const ElementLine& line, const std::vector<NodeId>& nodes, bool is_pmos,
                   string model, const Size& size) {
        const char side = is_pmos ? 'p' : 'n';
        NodeId drain = nodes[kDrain], source = nodes[kSource];
        if (drain == source) return; // (a capacitor, or a dummy of the layout)
        if (rail(drain) == side && rail(source) != side) {
            std::swap(drain, source); // (a netlist can have them either way)
        }
        const auto [place, is_new] =
            places.emplace(std::make_tuple(side, drain, nodes[kGate], source), all.size());
        if (is_new) {
            all.push_back({{&line},
                           is_pmos,
                           std::move(model),
                           drain,
                           nodes[kGate],
                           source,
                           size.length,
                           size.width,
                           size.fingers,
                           size.width * size.times,
                           size.has_fins,
                           size.text});
            if (nodes.size() > kBulk) nets[nodes[kBulk]].bulks.push_back(place->second);
            return;
        }
        Branch& one = all[place->second];
        one.lines.push_back(&line);
        if (!is_same(one.length, size.length)) one.length = 0;
        if (!is_same(one.fingers, size.fingers)) one.fingers = 0;
        if (!is_same(one.width, size.width)) one.width = 0;
        one.widths = one.widths == 0 || size.width == 0 ? 0 : one.widths + size.width * size.times;
        if (one.text != size.text) one.text.clear();
    };
    for_each_list(cell, [&](const auto& list) {
        for (const auto& d : list) {
            const DeviceKind kind = kinds_.of(d);
            if (kind.is_mosfet() && d.nodes.size() > kSource) {
                add(*d.line, d.nodes, kind.is_pmos(),
                    d.model == kNoId
                        ? ""
                        : ascii_lower(signal::without_bin(circuit_.models[d.model].name)),
                    size_of(d));
            } else {
                add_others(d.nodes, kind);
            }
        }
    });
    for (const Call& call : cell.calls) {
        const DeviceKind& kind = kinds_.of(call);
        const Cell& callee = circuit_.cells[call.cell];
        if (kind.is_mosfet() && call.nodes.size() > kSource) {
            add(*call.line, call.nodes, kind.is_pmos(), ascii_lower(name_of(callee)),
                size_of(call, callee));
        } else {
            add_others(call.nodes, kind);
        }
    }
    for (size_t k = 0; k < all.size(); ++k) {
        const int type = all[k].is_pmos;
        nets[all[k].source].sources[type].push_back(k);
        nets[all[k].drain].drains[type].push_back(k);
        nets[all[k].gate].gates[type].push_back(k);
    }

    // ---- current mirrors: a transistor whose gate is on its own drain, or on that of a cascode
    // above it, and all others with the same gate and source
    // by the gate and the source
    std::map<std::tuple<bool, NodeId, NodeId>, std::vector<size_t>> same;
    for (size_t k = 0; k < all.size(); ++k) {
        same[{all[k].is_pmos, all[k].gate, all[k].source}].push_back(k);
    }
    for (const auto& [key, list] : same) {
        if (list.size() < 2 || rail(std::get<1>(key)) != 0) continue;
        size_t reference = all.size();
        for (size_t k : list) {
            if (all[k].drain == all[k].gate) reference = k;
        }
        for (size_t n = 0; n < list.size() && reference == all.size(); ++n) {
            const Branch& one = all[list[n]];
            for (size_t c : nets[one.drain].sources[one.is_pmos]) {
                if (all[c].drain == one.gate && all[c].gate != one.gate) reference = list[n];
            }
        }
        if (reference == all.size()) continue;
        Match match;
        match.is_mirror = true;
        match.branches.push_back(all[reference]);
        for (size_t k : list) {
            if (k != reference) match.branches.push_back(all[k]);
        }
        found.push_back(std::move(match));
    }

    // ---- differential pairs: two with the same source, which only has a current source beside
    // them, and each with a load (else they can be two switches at one node). In a logic gate their
    // inputs also go to a transistor of the other type; those of a pair do so only when there is a
    // second pair for low voltages.
    auto has_load = [&](const Branch& one) {
        const Pins& pins = nets[one.drain];
        const int type = one.is_pmos;
        return rail(one.drain) != 0 || pins.others != 0 || !pins.drains[1 - type].empty() ||
               !pins.sources[1 - type].empty() || !pins.sources[type].empty();
    };
    for (size_t k = 0; k < all.size(); ++k) {
        const int type = all[k].is_pmos;
        const NodeId tail = all[k].source;
        if (rail(tail) != 0) continue;
        const Pins& pins = nets[tail];
        const std::vector<size_t>& two = pins.sources[type];
        if (two.size() != 2 || two[0] != k || !pins.gates[0].empty() || !pins.gates[1].empty() ||
            !pins.sources[1 - type].empty() || !pins.drains[1 - type].empty() ||
            pins.drains[type].size() + pins.others == 0) {
            continue;
        }
        const Branch &a = all[two[0]], &b = all[two[1]];
        if (a.gate == b.gate || a.drain == b.drain || a.drain == tail || b.drain == tail ||
            !has_load(a) || !has_load(b)) {
            continue;
        }
        if (std::any_of(pins.bulks.begin(), pins.bulks.end(),
                        [&](size_t t) { return t != two[0] && t != two[1]; })) {
            continue; // (a supply without the name of one)
        }
        // (a Schmitt trigger: the transistor below has the input of one of the two)
        if (std::any_of(pins.drains[type].begin(), pins.drains[type].end(),
                        [&](size_t t) { return all[t].gate == a.gate || all[t].gate == b.gate; })) {
            continue;
        }
        const std::vector<size_t>&left = nets[a.gate].gates[1 - type],
              &right = nets[b.gate].gates[1 - type];
        const bool is_logic = !left.empty() || !right.empty(),
                   are_two = left.size() == 1 && right.size() == 1 &&
                             all[left[0]].source == all[right[0]].source &&
                             rail(all[left[0]].source) == 0;
        if (is_logic && !are_two) continue;
        Match match;
        match.branches = {a, b};
        for (size_t t : pins.drains[type]) match.tails.push_back(all[t]);
        found.push_back(std::move(match));
    }
    return found;
}

void Navigator::write_matches(JsonWriter& out, const Cell& cell) const {
    out.begin_array();
    for (const Match& match : matches_in(cell)) {
        out.begin_object();
        out.string("kind", match.is_mirror ? "mirror" : "pair");
        out.key("branches");
        out.begin_array();
        for (const Branch& one : match.branches) {
            const Branch& first = match.branches.front();
            out.begin_object();
            out.key("names");
            out.begin_array();
            for (const ElementLine* line : one.lines) out.string(line->name());
            out.end_array();
            if (const double ratio = ratio_of(one, first); ratio != 0) out.real("ratio", ratio);
            if (!is_as_long(one, first)) out.boolean("isOtherLength", true);
            if (one.model != first.model) out.string("model", one.model);
            out.end_object();
        }
        out.end_array();
        out.end_object();
    }
    out.end_array();
}

} // namespace spice::view
