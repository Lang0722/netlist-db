#include "view/device_search.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>
#include <utility>

#include "elab/circuit_names.h"
#include "query/devices_on.h"
#include "query/signals.h"
#include "scan/number.h"
#include "text/chars.h"
#include "view/device_filter.h"
#include "view/device_values.h"
#include "view/name_reader.h"
#include "view/parameters.h"
#include "view/pattern.h"
#include "view/results.h"

namespace spice::view {

using query::DevicesOn;
using std::size_t;
using std::string;
using std::string_view;
using About = Condition::About;

namespace {

double number_in(string_view text) {
    ScannedNumber number;
    text = trim(text);
    return scan_number(text, number) && number.len == text.size() ? number.value : NAN;
}

string_view without_quotes(string_view text) {
    const bool has =
        text.size() > 1 && (text[0] == '\'' || text[0] == '"') && text.back() == text[0];
    return has ? text.substr(1, text.size() - 2) : text;
}

// ---------------------------------------------------------------------- values

struct Written {
    bool is_there = false;
    double number = NAN; // it is none, or nobody can calculate it
    string_view text;    // of a formula, or another word
};

// The values of a device by their names
class Values {
  public:
    virtual ~Values() = default;
    virtual Written find(string_view name) = 0;
};

template <class D>
class OfDevice : public Values {
  public:
    explicit OfDevice(const D& device) : device_(device) {}
    Written find(string_view name) override {
        Written found;
        for_each_value(device_, [&](string_view key, auto value) {
            if (!equals_ignore_case(key, name)) return;
            if constexpr (std::is_same_v<decltype(value), double>) {
                found = {true, value, {}};
            } else {
                found = {true, number_in(value), value};
            }
        });
        return found;
    }

  private:
    const D& device_;
};

// Of an X line that stands for a device
class OfCall : public Values {
  public:
    // `is_plain`: a number on the line is the value (not with `parhier=global`)
    OfCall(const Call& call, Parameters& parameters, bool is_plain)
        : call_(call), parameters_(parameters), is_plain_(is_plain) {}
    Written find(string_view name) override {
        const ElementLine& line = *call_.line;
        const std::vector<KeyValue>& params = line.subckt_call().params;
        for (size_t k = params.size(); k-- > 0;) { // (the last one counts)
            if (!equals_ignore_case(line.text(params[k].key), name)) continue;
            if (is_plain_ && params[k].value.is_number()) {
                return {true, params[k].value.as_number(), {}};
            }
            if (given_.empty()) given_ = parameters_.given(call_); // (in the order of the line)
            const Parameters::Value& one = given_[k];
            return {true, one.number.ok ? one.number.value : number_in(one.text), one.text};
        }
        return {};
    }

  private:
    const Call& call_;
    Parameters& parameters_;
    const bool is_plain_;
    std::vector<Parameters::Value> given_;
};

using Sizes = std::array<Written, kSizes>;

// `is_line`: an L or a C line, and no cell of a PDK, whose `l` is a length
Sizes sizes_of(Values& values, string_view kind, bool is_line) {
    const auto first = [&](std::initializer_list<string_view> names) {
        for (const string_view name : names) {
            if (const Written one = values.find(name); one.is_there) return one;
        }
        return Written{};
    };
    static const std::unordered_map<string_view, string_view> kMain = {
        {"resistor", "r"}, {"capacitor", "c"}, {"inductor", "l"}, {"vsource", "dc"},
        {"isource", "dc"}, {"e", "gain"},      {"g", "gain"},     {"f", "gain"},
        {"h", "gain"},     {"k", "coupling"}};
    Sizes all;
    all[kWidth] = first({"w", "wr", "wf"});
    if (!is_line) all[kLength] = first({"l", "lr", "lf"});
    all[kFingers] = first({"nf", "nr", "ng", "fingers"});
    all[kFins] = first({"nfin"});
    if (const auto main = kMain.find(kind); main != kMain.end()) {
        all[kValue] = values.find(main->second);
    }
    all[kTimes].number = 1;
    for (const string_view name : {"m", "multi", "mult"}) {
        const Written one = values.find(name);
        if (!one.is_there) continue;
        all[kTimes].is_there = true;
        all[kTimes].number *= one.number;
        if (std::isnan(one.number)) all[kTimes].text = one.text;
    }
    return all;
}

// ---------------------------------------------------------- the operating point

// A word for how a transistor works: `off` for what the simulator calls `cutoff`
string region_word(string_view text) {
    static constexpr std::array<std::pair<string_view, string_view>, 4> kWords = {
        {{"sat", "saturation"}, {"lin", "linear"}, {"cut", "off"}, {"sub", "subthreshold"}}};
    for (const auto& [start, word] : kWords) {
        if (starts_with_ignore_case(text, start)) return string(word);
    }
    return ascii_lower(text);
}

// Whether a word of the filter can be one of these
bool is_region(string_view word) {
    return word.size() > 2 &&
           is_one_of(region_word(word), {"saturation", "linear", "off", "subthreshold"});
}

// The numbers without their sign, as a PMOS has negative ones
struct Point {
    bool is_there = false;
    string region;
    std::map<string_view, double> numbers; // by the names that a filter has for them
};

Point point_of(const Results& results, Results::Number circuit, size_t part, string_view kind) {
    Point point;
    std::map<string, double, std::less<>> all;
    string region;
    point.is_there = results.values_of(circuit, part, region,
                                       [&](string_view name, double x) { all[string(name)] = x; });
    if (!point.is_there) return point;
    const auto at = [&](string_view name) {
        const auto one = all.find(name);
        return one == all.end() ? NAN : one->second;
    };
    double id = at("id");
    for (const string_view other : {"ic", "i"}) {
        if (std::isnan(id)) id = at(other);
    }
    id = std::abs(id);
    const double vgs = at("vgs"), vds = at("vds"), vth = at("vth"), vdsat = at("vdsat"),
                 gm = at("gm");
    point.region = region_word(region);
    const double vov = (kind == "pmos" ? -1 : 1) * (vgs - vth),
                 margin = point.region == "off" ? NAN : std::abs(vds) - std::abs(vdsat),
                 gmid = gm > 0 && id > 1e-12 ? gm / id : NAN;
    point.numbers = {{"id", id},
                     {"current", id},
                     {"vgs", std::abs(vgs)},
                     {"vds", std::abs(vds)},
                     {"vth", std::abs(vth)},
                     {"vdsat", std::abs(vdsat)},
                     {"vov", vov},
                     {"margin", margin},
                     {"gm", gm},
                     {"gds", at("gds")},
                     {"gm/id", gmid},
                     {"gmid", gmid}};
    return point;
}

} // namespace

// ------------------------------------------------------------------ the search

class DeviceSearch {
  public:
    DeviceSearch(Navigator& in, std::vector<Condition> conditions, FoundDevices& found)
        : in_(in), conditions_(std::move(conditions)), found_(found),
          is_followed_(conditions_.size(), false), is_pin_(conditions_.size(), false) {}

    bool run(string_view path, size_t first, size_t most, string& fault);

  private:
    // An instance, or several that are alike
    struct Site {
        string path; // of the first one
        Count copies = 1;
        bool has_parts = false; // only these of its cell can fit, in order
        std::vector<std::uint32_t> parts;
    };
    // A device in the cell of a site
    struct Seen {
        const ElementLine& line;
        string_view kind, model;
        const std::vector<NodeId>& nodes;
        const SubcktDef* callee;
        size_t part;
        Values& values;
        bool has_sizes = false, has_point = false; // they are read when a condition asks for them
        Sizes sizes{};
        Point point{};
    };
    using Nets = std::vector<char>; // by node: whether it has the name that a condition asks for

    // ---- where to look
    bool can_be_followed(size_t k) const;
    void follow_nets(const string& path, std::vector<Site>& sites);
    void add_alike(DevicesOn& on, const signal::CellTables& tables, const Place& at,
                   std::vector<Site>& sites) const;
    void add_instances(Place& at, DevicesOn* on, const DevicesOn::Spot* spot,
                       const signal::CellTables* tables, std::vector<Site>& sites) const;
    std::vector<std::uint32_t> parts_on(DevicesOn& on, const DevicesOn::Spot& spot,
                                        const signal::CellTables& tables, const Cell& cell) const;
    static void enter(Place& at, const Call& call, const Circuit& circuit);

    // ---- what fits
    void look(const Site& site, size_t first, size_t most);
    bool fits(Seen& one);
    bool holds(size_t k, Seen& one);
    bool is_word_of(const Condition& c, Seen& one);
    bool holds_size(const Condition& c, Seen& one) const;
    bool holds_other(size_t k, Seen& one);
    bool is_on(size_t k, const Seen& one);
    const Sizes& sizes_of_(Seen& one) const;
    const Point& point_of_(Seen& one) const;
    void count_size(Seen& one);

    // ---- what the netlist has at all
    template <class F>
    void for_each_device(const Cell& cell, F f) const; // f(line, nodes, kind, callee)
    bool has_pin(const string& name) const;
    bool has_value(const string& name) const;
    bool is_known(size_t k, string& fault) const;

    bool has_points() const { return in_.results_ != nullptr; }

    Navigator& in_;
    const std::vector<Condition> conditions_;
    FoundDevices& found_;
    std::vector<char> is_followed_;       // by condition: the sites have only what is on its net
    std::vector<char> is_pin_;            // by condition: some device has a pin of this name
    std::vector<size_t> order_;           // of the conditions: first those that cost least
    std::vector<Navigator::Below> cells_; // those below the level

    // Of the site
    const Cell* cell_ = nullptr;
    string cell_name_;
    const Site* site_ = nullptr;
    Results::Number number_ = Results::kNone;
    std::vector<Nets> nets_; // by condition; empty: nobody has asked

    std::unordered_map<string, size_t> sizes_; // in `all_sizes_`
    std::vector<SizeCount> all_sizes_;
};

// -------------------------------------------------------------- where to look

template <class F>
void DeviceSearch::for_each_device(const Cell& cell, F f) const {
    for (const Call& call : cell.calls) {
        const string_view kind = in_.devices_.kind_of(call);
        if (!is_block(kind)) f(*call.line, call.nodes, kind, in_.circuit_.cells[call.cell].def);
    }
    for_each_list(cell, [&](const auto& list) {
        for (const auto& device : list) {
            const string_view kind = in_.devices_.kind_of(device);
            if (!is_block(kind)) f(*device.line, device.nodes, kind, nullptr);
        }
    });
}

bool DeviceSearch::has_pin(const string& name) const {
    // (a million transistors have four names)
    std::set<std::tuple<RecordKind, string_view, size_t, const SubcktDef*>> seen;
    bool has = false;
    for (const Navigator::Below& one : cells_) {
        for_each_device(
            in_.circuit_.cells[one.cell],
            [&](const ElementLine& line, const std::vector<NodeId>& nodes, string_view kind,
                const SubcktDef* callee) {
                if (has || !seen.insert({line.kind(), kind, nodes.size(), callee}).second) {
                    return;
                }
                for (size_t k = 0; k < nodes.size(); ++k) {
                    has = has || usual_pin(kind, k) == name ||
                          equals_ignore_case(
                              Navigator::pin_name(line, kind, k, nodes.size(), callee), name);
                }
            });
        if (has) break;
    }
    return has;
}

// (only asked when nothing fits)
bool DeviceSearch::has_value(const string& name) const {
    for (const Navigator::Below& one : cells_) {
        const Cell& cell = in_.circuit_.cells[one.cell];
        bool has = false;
        for (const Call& call : cell.calls) {
            if (is_block(in_.devices_.kind_of(call))) continue;
            for (const KeyValue& p : call.line->subckt_call().params) {
                has = has || equals_ignore_case(call.line->text(p.key), name);
            }
        }
        for_each_list(cell, [&](const auto& list) {
            for (const auto& device : list) {
                if (has) return;
                for_each_value(device, [&](string_view key, auto) {
                    has = has || equals_ignore_case(key, name);
                });
            }
        });
        if (has) return true;
    }
    return false;
}

bool DeviceSearch::is_known(size_t k, string& fault) const {
    const Condition& c = conditions_[k];
    const bool is_at_point = c.about == About::AtPoint || c.about == About::Region;
    if (is_followed_[k] || (c.about != About::Other && !is_at_point)) return true;
    if (c.about == About::Other && is_pin_[k] && !c.is_of_numbers()) return true;
    if (is_at_point && has_points()) return true;
    if (c.about != About::Region && has_value(c.name)) return true;
    fault = is_at_point ? c.name + " needs the operating point of a simulation"
                        : "No device here has a value " + c.name;
    return false;
}

// A net that the level has is followed; any other name is looked for in each cell
bool DeviceSearch::can_be_followed(size_t k) const {
    const Condition& c = conditions_[k];
    return c.is == Condition::Is::Equal && !is_pattern(c.value) &&
           (c.about == About::Net || (c.about == About::Other && is_pin_[k]));
}

void DeviceSearch::follow_nets(const string& path, std::vector<Site>& sites) {
    Place at;
    if (!in_.find_place(path, at)) return; // (a list of cells has no nets)
    string rest;
    const query::Session& session = in_.signals_at(path, rest);
    const bool is_by_instance = found_.is_by_instance;
    session.with_signals([&](query::Signals& signals) {
        query::SignalQuestion question(signals);
        signal::Place scope = 0;
        query::QueryError error;
        std::vector<string> notes;
        if (!question.find_instance(rest, scope, error)) return;
        std::vector<query::AskedPin> asked;
        for (size_t k = 0; k < conditions_.size(); ++k) {
            if (!can_be_followed(k)) continue;
            const Condition& c = conditions_[k];
            signal::Net net = 0;
            bool is_there = question.find_net(rest, scope, c.value, net, notes, error);
            if (Named named; !is_there && NameReader(in_).read(c.value, {path}, named) &&
                             named.what == Named::What::Net) { // (`/I0/net3` of Virtuoso)
                string level;
                is_there =
                    in_.have_one_root(path, named.at, level) &&
                    question.find_net("", 0, level.empty() ? named.name : level + "." + named.name,
                                      net, notes, error);
            }
            if (!is_there) {
                found_.names.push_back(c.value);
                continue;
            }
            asked.push_back({net, c.about == About::Net ? string() : c.name});
            found_.nets.push_back(question.name_of(net));
            is_followed_[k] = true;
        }
        if (asked.empty()) return;
        DevicesOn on(question, scope, std::move(asked), "");
        if (is_by_instance) {
            add_instances(at, &on, &on.start(), &signals.tables(), sites);
        } else {
            add_alike(on, signals.tables(), at, sites);
        }
    });
}

// The devices of a cell that are on the nets. `cell`: the one that the Navigator has for it; its
// lines have the same numbers
std::vector<std::uint32_t> DeviceSearch::parts_on(DevicesOn& on, const DevicesOn::Spot& spot,
                                                  const signal::CellTables& tables,
                                                  const Cell& cell) const {
    std::vector<std::uint32_t> parts;
    const size_t devices = device_count(cell);
    for (const std::uint32_t line : on.lines_near(spot)) {
        const bool is_device = line < devices
                                   ? !tables.is_wire(spot.cell, line)
                                   : !is_block(in_.devices_.kind_of(cell.calls[line - devices]));
        if (is_device && on.is_on(spot, line, nullptr)) parts.push_back(line);
    }
    return parts;
}

// The sites with devices on the nets; of instances that are alike one
void DeviceSearch::add_alike(DevicesOn& on, const signal::CellTables& tables, const Place& at,
                             std::vector<Site>& sites) const {
    struct Group {
        DevicesOn::Spot spot;
        const Cell* cell; // that of the Navigator
        string path;
        std::vector<std::uint32_t> way; // the numbers of the calls that lead to it
        Count copies = 1;
    };
    const auto is_before = [](const std::vector<std::uint32_t>& a,
                              const std::vector<std::uint32_t>& b) {
        return a.size() != b.size() ? a.size() < b.size() : a < b;
    };
    // A cell has a greater number than those that it calls: so the callers come first
    std::map<std::vector<std::uint32_t>, Group, std::greater<>> open;
    open.emplace(on.key_of(on.start()), Group{on.start(), at.cell, at.path, {}, 1});
    std::vector<std::pair<std::vector<std::uint32_t>, Site>> all;
    while (!open.empty()) {
        const Group group = std::move(open.begin()->second);
        open.erase(open.begin());
        const size_t devices = device_count(*group.cell);
        for (const std::uint32_t line : on.lines_near(group.spot)) {
            if (line < devices) continue;
            const std::uint32_t number = line - static_cast<std::uint32_t>(devices);
            const Call& call = group.cell->calls[number];
            DevicesOn::Spot below;
            if (!is_block(in_.devices_.kind_of(call)) ||
                !on.enter(group.spot, line, nullptr, below)) {
                continue;
            }
            std::vector<std::uint32_t> way = group.way;
            way.push_back(number);
            const string path = group.path + (group.path.empty() ? "" : ".") + string(call.name());
            const std::vector<std::uint32_t> key = on.key_of(below);
            const auto known = open.find(key);
            if (known == open.end()) {
                open.emplace(key, Group{std::move(below), &in_.circuit_.cells[call.cell], path,
                                        std::move(way), group.copies});
                continue;
            }
            Group& same = known->second;
            same.copies = add_counts(same.copies, group.copies);
            if (is_before(way, same.way)) same.way = std::move(way), same.path = path;
        }
        Site site{group.path, group.copies, true, {}};
        site.parts = parts_on(on, group.spot, tables, *group.cell);
        if (!site.parts.empty()) all.emplace_back(group.way, std::move(site));
    }
    std::sort(all.begin(), all.end(),
              [&](const auto& a, const auto& b) { return is_before(a.first, b.first); });
    for (auto& [way, site] : all) sites.push_back(std::move(site));
}

void DeviceSearch::enter(Place& at, const Call& call, const Circuit& circuit) {
    at.way.push_back(&call);
    at.cell = &circuit.cells[call.cell];
    at.path += (at.path.empty() ? "" : ".") + string(call.name());
}

// Each instance that the listing has, from `at` on. `on`: only what is on these nets; else null
void DeviceSearch::add_instances(Place& at, DevicesOn* on, const DevicesOn::Spot* spot,
                                 const signal::CellTables* tables, std::vector<Site>& sites) const {
    if (in_.results_->number_of(at) == Results::kNone) return;
    Site site{at.path, 1, on != nullptr, {}};
    if (on != nullptr) site.parts = parts_on(*on, *spot, *tables, *at.cell);
    if (on == nullptr || !site.parts.empty()) sites.push_back(std::move(site));
    const Cell& cell = *at.cell;
    const size_t devices = device_count(cell), length = at.path.size();
    for (size_t k = 0; k < cell.calls.size(); ++k) {
        const Call& call = cell.calls[k];
        DevicesOn::Spot below;
        if (!is_block(in_.devices_.kind_of(call)) ||
            (on != nullptr &&
             !on->enter(*spot, static_cast<std::uint32_t>(devices + k), nullptr, below))) {
            continue;
        }
        enter(at, call, in_.circuit_);
        add_instances(at, on, &below, tables, sites);
        at.way.pop_back();
        at.cell = &cell;
        at.path.resize(length);
    }
}

// ------------------------------------------------------------------ what fits

const Sizes& DeviceSearch::sizes_of_(Seen& one) const {
    if (!one.has_sizes) {
        const bool is_line =
            one.line.kind() == RecordKind::Inductor || one.line.kind() == RecordKind::Capacitor;
        one.sizes = sizes_of(one.values, one.kind, is_line);
        one.has_sizes = true;
    }
    return one.sizes;
}

const Point& DeviceSearch::point_of_(Seen& one) const {
    if (!one.has_point && number_ != Results::kNone) {
        one.point = point_of(*in_.results_, number_, one.part, one.kind);
    }
    one.has_point = true;
    return one.point;
}

bool DeviceSearch::is_word_of(const Condition& c, Seen& one) {
    return c.is_part_of(one.line.name()) || c.is_part_of(one.model) || c.is_part_of(one.kind) ||
           c.is_part_of(words_for(one.kind)) || c.is_part_of(cell_name_) ||
           (found_.is_by_instance && is_region(c.value) &&
            point_of_(one).region == region_word(c.value));
}

bool DeviceSearch::holds_size(const Condition& c, Seen& one) const {
    const Sizes& sizes = sizes_of_(one);
    const double w = sizes[kWidth].number, l = sizes[kLength].number, m = sizes[kTimes].number;
    const double x = c.name == "w"       ? w
                     : c.name == "l"     ? l
                     : c.name == "m"     ? m
                     : c.name == "nf"    ? sizes[kFingers].number
                     : c.name == "value" ? sizes[kValue].number
                     : c.name == "width" ? w * m
                     : c.name == "wl"    ? w * l * (std::isnan(m) ? 1 : m)
                                         : w / l;
    return !std::isnan(x) && c.holds(x);
}

// Whether the net of the name, as the cell calls it, is on a pin: on the one that the condition
// is about
bool DeviceSearch::is_on(size_t k, const Seen& one) {
    const Condition& c = conditions_[k];
    Nets& nets = nets_[k];
    if (nets.empty()) {
        const size_t shared = in_.circuit_.shared_nodes.size(), ports = cell_->ports;
        nets.assign(shared + ports + cell_->nodes.size() + cell_->inner_nodes.size(), 0);
        for (size_t node = 0; node < nets.size(); ++node) {
            const size_t own = node - shared - ports;
            const bool is_own = node >= shared + ports && own < cell_->nodes.size();
            nets[node] = is_own ? c.is_same(cell_->nodes[own])
                                : c.is_same(in_.net_name(*cell_, static_cast<NodeId>(node)));
        }
        if (is_ground_name(c.value)) nets[kGround] = 1;
    }
    for (size_t pin = 0; pin < one.nodes.size(); ++pin) {
        const NodeId node = one.nodes[pin];
        if (node >= nets.size() || nets[node] == 0) continue; // (kNoId is greater)
        if (c.about == About::Net || usual_pin(one.kind, pin) == c.name ||
            equals_ignore_case(
                Navigator::pin_name(one.line, one.kind, pin, one.nodes.size(), one.callee),
                c.name)) {
            return true;
        }
    }
    return false;
}

// A pin, or a value of this name
bool DeviceSearch::holds_other(size_t k, Seen& one) {
    const Condition& c = conditions_[k];
    const bool is_equal = c.is == Condition::Is::Equal;
    if (!c.is_of_numbers() && is_pin_[k]) return is_on(k, one) == is_equal;
    const Written value = one.values.find(c.name);
    if (!value.is_there) return false;
    if (c.has_number() && !std::isnan(value.number)) return c.holds(value.number);
    return !c.is_of_numbers() && !value.text.empty() &&
           c.is_same(without_quotes(value.text)) == is_equal;
}

bool DeviceSearch::holds(size_t k, Seen& one) {
    const Condition& c = conditions_[k];
    const auto is = [&](bool is_same) { return is_same == (c.is == Condition::Is::Equal); };
    switch (c.about) {
    case About::Word: return is_word_of(c, one);
    case About::Name: return is(c.is_same(one.line.name()));
    case About::Model: return is(c.is_same(one.model));
    case About::Cell: return is(c.is_same(cell_name_));
    case About::Type: return is(c.is_same(one.kind) || c.is_same(words_for(one.kind)));
    case About::Path: return is(c.is_same(site_->path));
    case About::Net: return is(is_on(k, one));
    case About::Size: return holds_size(c, one);
    case About::Region: {
        const string& region = point_of_(one).region;
        return !region.empty() && is(region == region_word(c.value) || c.is_same(region));
    }
    case About::AtPoint: {
        if (!has_points()) return holds_other(k, one);
        const auto x = point_of_(one).numbers.find(c.name);
        return x != one.point.numbers.end() && !std::isnan(x->second) && c.holds(x->second);
    }
    case About::Other: return holds_other(k, one);
    }
    return false;
}

bool DeviceSearch::fits(Seen& one) {
    return std::all_of(order_.begin(), order_.end(), [&](size_t k) { return holds(k, one); });
}

void DeviceSearch::count_size(Seen& one) {
    const Sizes& sizes = sizes_of_(one);
    const string_view model = one.model.empty() ? words_for(one.kind) : one.model;
    string key(model);
    std::array<double, kSizes> numbers{};
    for (size_t k = 0; k < kSizes; ++k) {
        numbers[k] = k == kTimes && sizes[k].number == 1 ? NAN : sizes[k].number;
        // (2.7e-8 and 2.6999999999999998e-8 are one size)
        const auto rounded = static_cast<float>(numbers[k]);
        key.append(reinterpret_cast<const char*>(&rounded), sizeof rounded);
        if (std::isnan(sizes[k].number)) key.append(sizes[k].text);
    }
    const auto [known, is_new] = sizes_.emplace(std::move(key), all_sizes_.size());
    if (is_new) {
        SizeCount& size = all_sizes_.emplace_back();
        size.model = model;
        size.numbers = numbers;
        for (size_t k = 0; k < kSizes; ++k) {
            if (std::isnan(sizes[k].number)) size.texts[k] = sizes[k].text;
        }
    }
    SizeCount& size = all_sizes_[known->second];
    ++size.count;
    size.copies = add_counts(size.copies, site_->copies);
}

// The devices of a site that fit, in the order of Navigator::write_elements
void DeviceSearch::look(const Site& site, size_t first, size_t most) {
    Place at;
    if (!in_.find_place(site.path, at)) return;
    site_ = &site;
    cell_ = at.cell;
    cell_name_ = in_.name_of(*cell_);
    number_ = has_points() ? in_.results_->number_of(at) : Results::kNone;
    nets_.assign(conditions_.size(), {});
    Parameters parameters(in_.session_, in_.circuit_, at);
    const bool is_plain = in_.session_.top().scope.parhier() != ParHier::Global;
    std::unordered_set<const ElementLine*> shown;

    const auto add = [&](Seen one) {
        if (site.has_parts && !std::binary_search(site.parts.begin(), site.parts.end(),
                                                  static_cast<std::uint32_t>(one.part))) {
            return;
        }
        if (!fits(one)) return;
        ++found_.fit;
        found_.fit_copies = add_counts(found_.fit_copies, site.copies);
        count_size(one);
        if (found_.fit >= first && found_.shown < most) {
            shown.insert(&one.line);
            ++found_.shown;
        }
    };
    size_t part = device_count(*cell_);
    for (const Call& call : cell_->calls) {
        const size_t number = part++;
        const string_view kind = in_.devices_.kind_of(call);
        if (is_block(kind)) continue;
        const SubcktDef* def = in_.circuit_.cells[call.cell].def;
        OfCall values(call, parameters, is_plain);
        add({*call.line, kind, def->name(), call.nodes, def, number, values});
    }
    part = 0;
    for_each_list(*cell_, [&](const auto& list) {
        for (const auto& device : list) {
            const size_t number = part++;
            const string_view kind = in_.devices_.kind_of(device);
            if (is_block(kind)) continue;
            string_view model;
            if (device.model != kNoId) {
                const spice::ModelCard& card = in_.circuit_.models[device.model];
                model = card.card == nullptr ? string_view(card.name) : without_bin(card.name);
            }
            OfDevice values(device);
            add({*device.line, kind, model, device.nodes, nullptr, number, values});
        }
    });
    if (shown.empty()) return;
    JsonWriter out;
    out.begin_object();
    out.string("path", at.path);
    out.string("cell", cell_name_);
    out.number("copies", site.copies);
    if (cell_->def != nullptr) {
        in_.write_place(out, cell_->def->file, cell_->def->def->name.line);
    } else {
        out.string("file", in_.usual_path(in_.session_.deck().files.front()->path));
    }
    out.key("devices");
    out.begin_array();
    in_.write_elements(
        out, *cell_, parameters, number_, false,
        [&](const ElementLine& line, string_view) { return shown.count(&line) != 0; });
    out.end_array();
    out.end_object();
    found_.part += (found_.part.empty() ? "" : ",") + out.take();
}

bool DeviceSearch::run(string_view path, size_t first, size_t most, string& fault) {
    std::vector<Navigator::Below> starts;
    if (!in_.starts_at(path, starts)) {
        fault = "no instance has this path";
        return false;
    }
    cells_ = in_.below(starts);
    for (const Navigator::Below& one : cells_) {
        size_t n = 0;
        for_each_device(in_.circuit_.cells[one.cell],
                        [&](const ElementLine&, const std::vector<NodeId>&, string_view,
                            const SubcktDef*) { ++n; });
        found_.all += n;
        found_.all_copies = add_counts(found_.all_copies, multiply_counts(n, one.copies));
    }
    for (size_t k = 0; k < conditions_.size(); ++k) {
        const Condition& c = conditions_[k];
        if (c.about == About::Other && !c.is_of_numbers()) is_pin_[k] = has_pin(c.name);
        found_.is_by_instance =
            found_.is_by_instance ||
            (has_points() && (c.about == About::AtPoint || c.about == About::Region ||
                              (c.about == About::Word && is_region(c.value))));
    }
    std::vector<Site> sites;
    const auto can_follow = [&] {
        for (size_t k = 0; k < conditions_.size(); ++k) {
            if (can_be_followed(k)) return true;
        }
        return false;
    };
    if (can_follow()) follow_nets(string(path), sites);
    const bool is_followed =
        std::find(is_followed_.begin(), is_followed_.end(), true) != is_followed_.end();
    if (!is_followed) {
        for (const Navigator::Below& start : starts) {
            Place at;
            if (found_.is_by_instance && in_.find_place(start.path, at)) {
                add_instances(at, nullptr, nullptr, nullptr, sites);
            }
        }
        for (const Navigator::Below& one : cells_) {
            if (!found_.is_by_instance) sites.push_back({one.path, one.copies, false, {}});
        }
    }
    for (size_t k = 0; k < conditions_.size(); ++k) {
        if (!is_followed_[k]) order_.push_back(k);
    }
    const auto cost = [&](size_t k) {
        const About about = conditions_[k].about;
        if (about == About::Word) return found_.is_by_instance ? 1 : 0;
        return about <= About::Type || about == About::Path ? 0
               : about == About::Net                        ? 2
               : about == About::Size                       ? 3
               : about == About::Other                      ? 4
                                                            : 5;
    };
    std::stable_sort(order_.begin(), order_.end(),
                     [&](size_t a, size_t b) { return cost(a) < cost(b); });
    for (const Site& site : sites) look(site, first, most);
    if (found_.fit == 0) {
        for (size_t k = 0; k < conditions_.size(); ++k) {
            if (!is_known(k, fault)) return false;
        }
    }
    constexpr size_t kMostSizes = 100;
    found_.different_sizes = all_sizes_.size();
    const size_t some = std::min(kMostSizes, all_sizes_.size());
    std::vector<size_t> by_count(all_sizes_.size());
    for (size_t k = 0; k < by_count.size(); ++k) by_count[k] = k;
    std::partial_sort(by_count.begin(), by_count.begin() + static_cast<std::ptrdiff_t>(some),
                      by_count.end(), [&](size_t a, size_t b) {
                          const size_t more = all_sizes_[a].count, less = all_sizes_[b].count;
                          return more != less ? more > less : a < b;
                      });
    for (size_t k = 0; k < some; ++k) found_.sizes.push_back(std::move(all_sizes_[by_count[k]]));
    found_.part = "{\"cells\":[" + found_.part + "]}";
    return true;
}

bool search_devices(Navigator& in, string_view path, string_view filter, size_t first, size_t most,
                    FoundDevices& found, string& fault) {
    std::vector<Condition> conditions;
    if (!read_filter(filter, conditions, fault)) return false;
    return DeviceSearch(in, std::move(conditions), found).run(path, first, most, fault);
}

} // namespace spice::view
