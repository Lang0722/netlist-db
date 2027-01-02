#include "view/changes.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "deck/paths.h"
#include "query/analyses.h"
#include "query/show.h"
#include "query/subckts.h"
#include "spice/netlist.h"
#include "text/chars.h"

namespace spice::view {

using namespace query;
using std::size_t;
using std::string;
using std::string_view;

namespace {

constexpr size_t kNone = ~size_t{0};

// A value on the line of an element: `text` as it is written, `key` the same for each way to write
// it
struct Written {
    string name, text, key;
};

string key_of(string_view text) {
    string key;
    for (char c : ascii_lower(text)) {
        if (std::strchr(" \t\r\n'\"{}", c) == nullptr) key += c;
    }
    return key;
}
string key_of(const Value& value, string_view text) {
    if (!value.is_number()) return key_of(text);
    char out[40];
    std::snprintf(out, sizeof out, "%.9g", value.as_number());
    return out;
}

bool is_in(string_view name, std::initializer_list<const char*> names) {
    return std::any_of(names.begin(), names.end(), [&](const char* one) { return name == one; });
}
// What follows from the layout, and changes with each extraction (as in media/words.js). The second
// line is of newer processes: distances to the neighbours, `sa1`, `spa2`, `sodx1`
bool is_layout(string_view name) {
    while (!name.empty() && name.back() >= '0' && name.back() <= '9') name.remove_suffix(1);
    return is_in(name, {"ad",    "as",    "pd",    "ps",       "nrd",  "nrs",   "sa",    "sb",
                        "sd",    "sc",    "sca",   "scb",      "scc",  "sapb",  "sbpb",  "rdc",
                        "rsc",   "geo",   "lpe",   "dfm_flag", "sw",   "spa",   "spb",   "spba",
                        "sap",   "spmt",  "spomt", "spbmt",    "sodx", "sodxa", "sodxb", "sody",
                        "sodya", "sodyb", "sodym", "enx",      "eny",  "rex",   "rey"});
}
bool is_one(const string& name) { return is_in(name, {"m", "nf", "ng", "multi", "mult", "mf"}); }

// The values on a line by their names. What has none there has the one of the answers to `children`
std::vector<Written> values_of(const ElementLine& line, string_view model) {
    std::vector<Written> all;
    auto add = [&](string_view name, const Value& value) {
        if (!value.is_set()) return;
        const string_view text = line.text(value.text());
        all.push_back({ascii_lower(name), one_line(text, false), key_of(value, text)});
    };
    auto add_params = [&](const std::vector<KeyValue>& params) {
        for (const KeyValue& p : params) add(line.text(p.key), p.value);
    };
    auto add_list = [&](string_view name, string text, const std::vector<Value>& values) {
        string key = ascii_lower(text);
        for (const Value& value : values) {
            const string_view one = line.text(value.text());
            text += text.empty() ? "" : " ";
            for (char c : one_line(one, false)) {
                if (!is_space(c)) text += c; // (a blank would begin another entry)
            }
            key += " " + key_of(value, one);
        }
        if (!text.empty()) all.push_back({string(name), std::move(text), std::move(key)});
    };
    auto add_names = [&](string_view name, const std::vector<Span>& spans) {
        string text;
        for (Span span : spans) text += (text.empty() ? "" : " ") + string(line.text(span));
        if (!text.empty()) all.push_back({string(name), text, ascii_lower(text)});
    };
    const RecordKind kind = line.kind();
    switch (kind) {
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor: {
        const Passive& p = line.passive();
        const char* value = kind == RecordKind::Resistor    ? "r"
                            : kind == RecordKind::Capacitor ? "c"
                                                            : "l";
        size_t n = 0;
        auto word = [&](const Value& one) {
            if (!one.is_set() || equals_ignore_case(line.text(one.text()), model)) return;
            add(n == 0 ? string(value) : "tc" + std::to_string(n), one);
            ++n;
        };
        word(p.word);
        for (const Value& one : p.more_words) word(one);
        add(value, p.key);
        add_params(p.params);
        break;
    }
    case RecordKind::VoltageSource:
    case RecordKind::CurrentSource:
    case RecordKind::Port: {
        const Source& s = line.source();
        add("dc", s.dc);
        add("ac", s.ac_mag);
        add("acphase", s.ac_phase);
        if (s.func_name.is_set()) add_list("waveform", string(line.text(s.func_name)), s.func_args);
        add_params(s.func_params);
        add_params(s.params);
        break;
    }
    case RecordKind::Mosfet: {
        static constexpr const char* kPlaces[] = {"l", "w", "ad", "as", "pd", "ps", "nrd", "nrs"};
        const Mosfet& m = line.mosfet();
        for (size_t k = 0; k < m.positional.size() && k < std::size(kPlaces); ++k) {
            add(kPlaces[k], m.positional[k]);
        }
        add_params(m.params);
        break;
    }
    case RecordKind::Bjt:
    case RecordKind::Jfet:
    case RecordKind::Diode: {
        const ModelElement& e = line.model_element();
        for (size_t k = 0; k < e.positional.size() && k < 2; ++k) {
            add(k == 0 ? "area" : "pj", e.positional[k]);
        }
        add_params(e.params);
        break;
    }
    case RecordKind::SubcktCall: add_params(line.subckt_call().params); break;
    case RecordKind::ControlledSource: {
        const ControlledSource& c = line.controlled_source();
        if (c.function.is_set()) add_list("form", string(line.text(c.function)), {});
        add_list(c.function.is_set() ? "values" : "gain", "", c.coeffs);
        if (!c.by_nodes()) add_names("controls", c.inputs);
        add_params(c.params);
        break;
    }
    case RecordKind::MutualInductor: {
        const MutualInductor& k = line.mutual_inductor();
        add_names("inductors", k.inductors);
        add("coupling", k.word);
        add("coupling", k.key);
        add_params(k.params);
        break;
    }
    case RecordKind::Multiport: add_params(line.multiport().params); break;
    default: break;
    }
    return all;
}

std::uint64_t mix(std::uint64_t a, std::uint64_t b) {
    a = (a ^ (b + 0x9e3779b97f4a7c15u + (a << 6) + (a >> 2))) * 0xff51afd7ed558ccdu;
    return a ^ (a >> 32);
}
std::uint64_t hash(string_view text) { return std::hash<string_view>{}(text); }

// The same names, in the same order
template <class Names>
bool are_same(const Names& a, const Names& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                      [](string_view x, string_view y) { return equals_ignore_case(x, y); });
}

// The `.param` lines of a level
void add_params_of(const Level& level, std::vector<Written>& all) {
    for (const Item<KeyValue>& p : level.params) {
        const string_view text = p.text(p->value.text());
        all.push_back({ascii_lower(p.text(p->key)), one_line(text, false), key_of(p->value, text)});
    }
    for (const Item<ParamFunction>& f : level.functions) {
        string name = string(f.text(f->name)) + "(";
        for (size_t k = 0; k < f->args.size(); ++k) {
            name += (k == 0 ? "" : ",") + string(f.text(f->args[k]));
        }
        all.push_back({ascii_lower(name) + ")", one_line(f.text(f->body.text()), false),
                       key_of(f.text(f->body.text()))});
    }
}

// The parameters of a cell with their defaults, and those in its body
std::vector<Written> defaults_of(const Cell& cell) {
    std::vector<Written> all;
    if (cell.def == nullptr) return all;
    for (const KeyValue& p : cell.def->def->params) {
        const string_view text = text_of(cell.def->file->text, p.value.text());
        all.push_back({ascii_lower(text_of(cell.def->file->text, p.key)), one_line(text, false),
                       key_of(p.value, text)});
    }
    add_params_of(cell.def->body, all);
    return all;
}

// The pins that belong together in two versions, by their places there; `kNone`: it is new, or gone
using Pairs = std::vector<std::pair<size_t, size_t>>;
Pairs pairs_by_place(size_t was, size_t now) {
    Pairs all;
    for (size_t k = 0; k < std::max(was, now); ++k) {
        all.emplace_back(k < was ? k : kNone, k < now ? k : kNone);
    }
    return all;
}
// Those with the same name; and if there are as many as before, also one that has another name now,
// by its place
Pairs pairs_by_name(const std::vector<string>& was, const std::vector<string>& now) {
    if (was == now) return pairs_by_place(was.size(), now.size());
    std::unordered_map<string, size_t> places;
    for (size_t k = 0; k < was.size(); ++k) places.emplace(was[k], k);
    std::vector<size_t> partner(now.size(), kNone);
    std::vector<bool> is_used(was.size(), false);
    const auto take = [&](size_t j, size_t k) {
        if (partner[k] == kNone && !is_used[j]) partner[k] = j, is_used[j] = true;
    };
    for (size_t k = 0; k < now.size(); ++k) {
        if (const auto one = places.find(now[k]); one != places.end()) take(one->second, k);
    }
    if (was.size() == now.size()) {
        for (size_t k = 0; k < now.size(); ++k) take(k, k);
    }
    Pairs all;
    for (size_t k = 0; k < now.size(); ++k) all.emplace_back(partner[k], k);
    for (size_t k = 0; k < was.size(); ++k) {
        if (!is_used[k]) all.emplace_back(k, kNone);
    }
    return all;
}

using Row = std::array<string, 3>; // [what, was, now]
struct PinRow {
    Row row;
    string is_now; // what the old net is called now; empty: as before, or it is gone
};

// The values that are different; `with_layout` is set if some of the layout are too
std::vector<Row> differences(const std::vector<Written>& was, const std::vector<Written>& now,
                             bool& with_layout) {
    std::vector<Row> rows;
    auto find = [](const std::vector<Written>& all, const string& name) { // (the last one counts)
        const auto one = std::find_if(all.rbegin(), all.rend(),
                                      [&](const Written& w) { return w.name == name; });
        return one == all.rend() ? nullptr : &*one;
    };
    std::set<string_view> seen;
    auto look = [&](const std::vector<Written>& all) {
        for (const Written& one : all) {
            if (!seen.insert(one.name).second) continue;
            const Written* a = find(was, one.name);
            const Written* b = find(now, one.name);
            const string none = is_one(one.name) ? "1" : "";
            if ((a == nullptr ? none : a->key) == (b == nullptr ? none : b->key)) continue;
            if (is_layout(one.name)) {
                with_layout = true;
            } else {
                rows.push_back(
                    {one.name, a == nullptr ? none : a->text, b == nullptr ? none : b->text});
            }
        }
    };
    look(now);
    look(was);
    return rows;
}

void write(JsonWriter& out, const char* name, const std::vector<Row>& rows) {
    if (rows.empty()) return;
    out.key(name);
    out.begin_array();
    for (const Row& row : rows) {
        out.begin_array();
        for (const string& text : row) out.string(text);
        out.end_array();
    }
    out.end_array();
}

} // namespace

class Changes {
  public:
    Changes(const Navigator& was, const Navigator& now, const Texts& texts)
        : was_(was), now_(now),
          has_same_globals_(are_same(was.circuit_.shared_nodes, now.circuit_.shared_nodes)) {
        for (const auto& one : texts) written_.insert(one_spelling(one.path));
    }
    string answer();

  private:
    struct Element {
        const ElementLine* line;
        string_view kind; // `nmos`, ..., `block`
        string of;        // its model, or the cell of a block
        const std::vector<NodeId>* nodes;
        const SubcktDef* callee;
        size_t partner = kNone; // in the other version
        std::uint64_t look = 0; // see look_of
    };
    // One version of a cell
    struct Side {
        const Navigator& in;
        const Cell& cell;
        std::vector<Element> all;
        std::vector<NodeId> ports;
        // the nets whose name counts: ports, and those of all levels
        std::unordered_set<NodeId> fixed;
        std::unordered_map<NodeId, string> names;
    };
    // An element that is different
    struct Change {
        const char* is;
        const Element *now, *was; // null: not in that version
        std::vector<Row> values;
        std::vector<PinRow> pins;
        bool with_layout;
    };
    using Nets = std::unordered_map<NodeId, NodeId>; // of the old cell: the same net in the new one

    Side read(const Navigator& in, const Cell& cell) const;
    static const string& name(Side& side, NodeId node);
    static bool have_same_name(Side& a, NodeId x, Side& b, NodeId y) {
        return equals_ignore_case(name(a, x), name(b, y));
    }
    static std::vector<std::pair<size_t, size_t>> pins(const Element& a, const Element& b);
    static bool can_turn(const Element& e) {
        return (e.nodes->size() > kSource && is_transistor(e.kind)) ||
               (e.nodes->size() == 2 && (e.kind == "resistor" || e.kind == "capacitor"));
    }
    static size_t end_of_channel(const Element& e) {
        return is_transistor(e.kind) ? kSource : 1;
    } // the pin that is like pin 0
    void pair_ports(Side& a, Side& b);
    static void pair(Side& a, size_t j, Side& b, size_t k);
    static void pair_by_name(Side& a, Side& b);
    static bool is_same_text(const ElementLine& a, const ElementLine& b);
    bool has_same_pins(const SubcktDef* was, const SubcktDef* now);
    bool is_untouched(const Side& a, const Side& b);
    static bool is_same_device(const Element& x, const Element& y);
    static std::uint64_t look_of(const Element& e);
    static void make_looks(Side& a, Side& b);
    struct Places {
        std::vector<std::uint64_t> elements;
        std::unordered_map<NodeId, std::uint64_t> nets; // without a partner
    };
    static Places places_of(const Side& side, const std::unordered_map<NodeId, NodeId>& known,
                            size_t depth);
    void pair_by_place(Side& a, Side& b, Nets& nets, bool by_names) const;
    static void pair_by_nets(Side& a, Side& b, const Nets& nets);
    Nets match_nets(Side& a, Side& b, bool by_pins, bool by_names) const;
    Nets match(Side& a, Side& b) const;
    static string pin_name(const Element& e, size_t pin);
    static std::vector<PinRow> pin_differences(Side& a, Side& b, const Element& x, const Element& y,
                                               const Nets& nets);
    void find_renamed(const string& was, const string& now);
    static string about(const Element& e);
    void write_change(JsonWriter& out, const Change& row, Side& in) const;
    bool compare(size_t was, size_t now, JsonWriter& out);
    void write_place(JsonWriter& out, const Navigator& in, size_t definition) const;
    void write_lines(JsonWriter& out) const;
    void write_inside(JsonWriter& out) const;

    const Navigator& was_;
    const Navigator& now_;
    const bool has_same_globals_;
    // files that the person writes: a `.lib` section in them counts
    std::unordered_set<string> written_;
    // cells of was_: the one of now_ that has the same pins
    std::unordered_map<const SubcktDef*, const SubcktDef*> alike_;
    std::unordered_map<string, size_t> was_places_, now_places_; // of the definitions, by name
    // definitions of now_ that have another name in was_
    std::unordered_map<size_t, size_t> renamed_;
    std::vector<std::pair<size_t, size_t>> port_pairs_; // of the open cell
    // definitions of now_, each with how much is different in it
    std::vector<std::pair<size_t, size_t>> changed_;
};

// ---------------------------------------------------------------------------------- one version of
// a cell

Changes::Side Changes::read(const Navigator& in, const Cell& cell) const {
    Side side{in, cell, {}, in.port_nodes(cell), {}, {}};
    for (const Call& call : cell.calls) {
        const SubcktDef* callee = in.circuit_.cells[call.cell].def;
        const string_view kind = in.devices_.kind_of(call);
        side.all.push_back(
            {call.line, kind.empty() ? "block" : kind, def_name(callee), &call.nodes, callee});
    }
    for_each_list(cell, [&](const auto& list) {
        for (const auto& d : list) {
            const string_view kind = in.devices_.kind_of(d);
            side.all.push_back(
                {d.line, kind == "instance" ? "block" : kind,
                 d.model == kNoId ? "" : string(without_bin(in.circuit_.models[d.model].name)),
                 &d.nodes, nullptr});
        }
    });
    side.fixed.insert(side.ports.begin(), side.ports.end());
    for (NodeId k = 0; k < in.circuit_.shared_nodes.size(); ++k) side.fixed.insert(k);
    return side;
}

const string& Changes::name(Side& side, NodeId node) {
    const auto [place, is_new] = side.names.emplace(node, "");
    if (is_new) place->second = side.in.net_name(side.cell, node);
    return place->second;
}

// The pins of two versions of an element that belong together. (Those of a block have names if its
// line has as many as its cell)
std::vector<std::pair<size_t, size_t>> Changes::pins(const Element& a, const Element& b) {
    const auto has_names = [](const Element& e) {
        return e.callee != nullptr && e.callee->def->ports.size() == e.nodes->size();
    };
    const auto names = [](const Element& e) {
        std::vector<string> all;
        for (size_t k = 0; k < e.nodes->size(); ++k) all.push_back(ascii_lower(pin_name(e, k)));
        return all;
    };
    return has_names(a) && has_names(b) ? pairs_by_name(names(a), names(b))
                                        : pairs_by_place(a.nodes->size(), b.nodes->size());
}

void Changes::pair_ports(Side& a, Side& b) {
    const auto names = [](Side& side) {
        std::vector<string> all;
        for (size_t k = 0; k < side.ports.size(); ++k) {
            all.push_back(ascii_lower(side.in.port_name(side.cell, k)));
        }
        return all;
    };
    port_pairs_ = pairs_by_name(names(a), names(b));
}

// ------------------------------------------------------------------------- elements and nets that
// belong together

// Whether two elements are written in the same way, up to the next statement. (false: it may be the
// same circuit all the same)
bool Changes::is_same_text(const ElementLine& a, const ElementLine& b) {
    const auto rest = [](const ElementLine& line) {
        return string_view(line.file->text).substr(line.name_span().start);
    };
    const auto ends = [](string_view text,
                         size_t line) { // (a `+` goes on, and one can stand behind a comment)
        const size_t first = text.find_first_not_of(" \t\r", line);
        return first == string_view::npos || std::strchr("+*$/\n", text[first]) == nullptr;
    };
    const string_view x = rest(a), y = rest(b);
    for (size_t k = 0;; ++k) {
        const bool is_end = k == x.size(), is_other_end = k == y.size();
        if (is_end || is_other_end) return is_end && is_other_end;
        if (x[k] != y[k]) return false;
        if (x[k] == '\n' && ends(x, k + 1) && ends(y, k + 1)) return true;
    }
}

// Whether they are the same but for their names and what is on their pins
bool Changes::is_same_device(const Element& x, const Element& y) {
    if (x.kind != y.kind || !equals_ignore_case(x.of, y.of)) return false;
    bool with_layout = false;
    return is_same_text(*x.line, *y.line) ||
           differences(values_of(*x.line, x.of), values_of(*y.line, y.of), with_layout).empty();
}

void Changes::pair(Side& a, size_t j, Side& b, size_t k) {
    a.all[j].partner = k;
    b.all[k].partner = j;
}

void Changes::pair_by_name(Side& a, Side& b) {
    std::unordered_map<string, size_t> places;
    for (size_t k = 0; k < a.all.size(); ++k) {
        if (a.all[k].partner == kNone) places.emplace(ascii_lower(a.all[k].line->name()), k);
    }
    for (size_t k = 0; k < b.all.size(); ++k) {
        if (b.all[k].partner != kNone) continue;
        const auto one = places.find(ascii_lower(b.all[k].line->name()));
        if (one != places.end() && a.all[one->second].partner == kNone) pair(a, one->second, b, k);
    }
}

// Two nets are the same if more pins are on both than on any other pair. What that does not tell,
// the names do
Changes::Nets Changes::match_nets(Side& a, Side& b, bool by_pins, bool by_names) const {
    Nets nets;
    std::unordered_set<NodeId> taken;
    const auto take = [&](NodeId x, NodeId y) {
        if (nets.count(x) != 0 || taken.count(y) != 0) return;
        nets.emplace(x, y);
        taken.insert(y);
    };
    std::unordered_map<std::uint64_t, size_t> votes; // of a pair of nets
    const auto vote = [&](NodeId x, NodeId y) {
        if (x != kNoId && y != kNoId) ++votes[std::uint64_t{x} << 32 | y];
    };
    const auto count = [&] {
        nets.clear();
        taken.clear();
        for (const auto& [j, k] : port_pairs_) {
            if (j != kNone && k != kNone && a.ports[j] != kNoId && b.ports[k] != kNoId) {
                take(a.ports[j], b.ports[k]);
            }
        }
        struct Pair {
            NodeId x, y;
            size_t votes;
        };
        std::vector<Pair> all;
        for (const auto& [both, n] : votes) {
            const NodeId x = static_cast<NodeId>(both >> 32), y = static_cast<NodeId>(both);
            const bool is_same = by_names && have_same_name(a, x, b, y);
            if (is_same || (a.fixed.count(x) == 0 && b.fixed.count(y) == 0)) {
                all.push_back({x, y, 2 * n + is_same});
            }
        }
        std::sort(all.begin(), all.end(), [](const Pair& p, const Pair& q) {
            return std::tie(q.votes, p.x, p.y) < std::tie(p.votes, q.x, q.y);
        });
        for (const Pair& one : all) take(one.x, one.y);
    };
    if (by_pins) {
        // Elements of which it is not known yet which ends belong together. A name at the other end
        // does not tell it: it can be that of another net now
        std::vector<size_t> open;
        const auto same_name = [&](const Element& x, size_t j, const Element& y, size_t k) {
            return by_names && have_same_name(a, (*x.nodes)[j], b, (*y.nodes)[k]);
        };
        const auto vote_ends = [&](const Element& x, const Element& y, bool is_turned) {
            const size_t s = end_of_channel(x);
            vote((*x.nodes)[0], (*y.nodes)[is_turned ? s : 0]);
            vote((*x.nodes)[s], (*y.nodes)[is_turned ? 0 : s]);
        };
        for (size_t n = 0; n < b.all.size(); ++n) {
            const Element& y = b.all[n];
            if (y.partner == kNone) continue;
            const Element& x = a.all[y.partner];
            const bool can = can_turn(x) && can_turn(y) && x.nodes->size() == y.nodes->size();
            const size_t s = can ? end_of_channel(x) : 0;
            for (const auto& [j, k] : pins(x, y)) {
                if (j != kNone && k != kNone && !(can && (k == 0 || k == s))) {
                    vote((*x.nodes)[j], (*y.nodes)[k]);
                }
            }
            if (!can) continue;
            if (same_name(x, 0, y, 0) || same_name(x, s, y, s)) {
                vote_ends(x, y, false);
            } else {
                open.push_back(n);
            }
        }
        count();
        // Nets of which there is only one with such surroundings
        const auto vote_places = [&] {
            make_looks(a, b);
            std::unordered_map<NodeId, NodeId> own, old;
            for (const auto& [x, y] : nets) own.emplace(x, x), old.emplace(y, x);
            struct Both {
                NodeId x = kNoId, y = kNoId;
                size_t was = 0, now = 0;
            };
            std::unordered_map<std::uint64_t, Both> all;
            for (const auto& [node, number] : places_of(a, own, 4).nets) {
                if (Both& one = all[number]; ++one.was == 1) one.x = node;
            }
            for (const auto& [node, number] : places_of(b, old, 4).nets) {
                if (Both& one = all[number]; ++one.now == 1) one.y = node;
            }
            size_t n = 0;
            for (const auto& [number, one] : all) {
                if (one.was == 1 && one.now == 1) vote(one.x, one.y), ++n;
            }
            return n;
        };
        bool is_tried = false;
        for (size_t round = 0; !open.empty();
             ++round) { // the nets that are known tell it, and then more nets are
            std::vector<size_t> left;
            for (size_t n : open) {
                const Element& y = b.all[n];
                const Element& x = a.all[y.partner];
                const size_t s = end_of_channel(x);
                const auto same = [&](size_t j, size_t k) {
                    const auto one = nets.find((*x.nodes)[j]);
                    return one != nets.end() && one->second == (*y.nodes)[k];
                };
                if (same(0, 0) || same(s, s)) {
                    vote_ends(x, y, false);
                } else if (same(0, s) || same(s, 0)) {
                    vote_ends(x, y, true);
                } else {
                    left.push_back(n);
                }
            }
            if (left.size() == open.size() &&
                (is_tried ||
                 vote_places() == 0)) { // nothing else tells it: the names, or as they are written,
                                        // one at a time if there is time for that
                std::stable_partition(left.begin(), left.end(),
                                      [&](size_t n) { return is_transistor(b.all[n].kind); });
                const size_t most = round * votes.size() < 2'000'000 ? 1 : left.size();
                for (size_t k = 0; k < most; ++k) {
                    const Element& y = b.all[left[k]];
                    const Element& x = a.all[y.partner];
                    vote_ends(x, y,
                              same_name(x, 0, y, end_of_channel(x)) ||
                                  same_name(x, end_of_channel(x), y, 0));
                }
                left.erase(left.begin(), left.begin() + static_cast<std::ptrdiff_t>(most));
                is_tried = false;
            } else {
                is_tried = left.size() == open.size();
            }
            open = std::move(left);
            count();
        }
    } else {
        count();
    }
    if (!by_names) return nets;
    std::unordered_map<string, NodeId> left;
    for (const Element& y : b.all) {
        for (NodeId node : *y.nodes) {
            if (node != kNoId && taken.count(node) == 0) {
                left.emplace(ascii_lower(name(b, node)), node);
            }
        }
    }
    for (const Element& x : a.all) {
        for (NodeId node : *x.nodes) {
            if (node == kNoId || nets.count(node) != 0) continue;
            const auto one = left.find(ascii_lower(name(a, node)));
            if (one != left.end()) take(node, one->second);
        }
    }
    return nets;
}

// A number for all that is the same in two elements that are the same but for their names and nets
std::uint64_t Changes::look_of(const Element& e) {
    std::uint64_t look = mix(hash(e.kind), hash(ascii_lower(e.of)));
    std::set<string> values;
    for (const Written& w : values_of(*e.line, e.of)) {
        if (!is_layout(w.name) && !(is_one(w.name) && w.key == "1")) {
            values.insert(w.name + "=" + w.key);
        }
    }
    for (const string& value : values) look = mix(look, hash(value));
    return look;
}

void Changes::make_looks(Side& a, Side& b) {
    for (Side* side : {&a, &b}) {
        for (Element& e : side->all) {
            if (e.look == 0) e.look = look_of(e);
        }
    }
}

// Numbers for the elements and nets that also tell what is around them, up to `depth` elements
// away: nets that belong together count as one, the others by what is on them. `known`: each net
// that has a partner, as the net of the old version
Changes::Places Changes::places_of(const Side& side,
                                   const std::unordered_map<NodeId, NodeId>& known, size_t depth) {
    std::unordered_map<NodeId, std::uint64_t> nets, next;
    const auto number = [&](NodeId node) {
        const auto one = known.find(node);
        if (one != known.end()) return mix(1, one->second);
        const auto other = nets.find(node);
        return other == nets.end() ? std::uint64_t{2} : other->second;
    };
    std::vector<std::uint64_t> all(side.all.size());
    for (size_t round = 0;; ++round) {
        next.clear();
        for (size_t k = 0; k < side.all.size(); ++k) {
            const Element& e = side.all[k];
            const std::vector<NodeId>& nodes = *e.nodes;
            const bool can = can_turn(e);
            const size_t s = can ? end_of_channel(e) : 0;
            std::vector<std::uint64_t> pins;
            for (size_t n = 0; n < nodes.size(); ++n) {
                pins.push_back(mix(e.callee == nullptr ? (can && n == s ? 0 : n)
                                                       : hash(ascii_lower(pin_name(e, n))),
                                   number(nodes[n])));
            }
            std::uint64_t place = e.look;
            std::uint64_t sum = 0; // (the pins of a block can have another order)
            for (std::uint64_t pin : pins) sum += mix(3, pin);
            place = all[k] = mix(place, sum);
            if (round < depth) {
                for (size_t n = 0; n < nodes.size(); ++n) {
                    if (nodes[n] != kNoId && known.count(nodes[n]) == 0) {
                        next[nodes[n]] += mix(place, pins[n]);
                    }
                }
            }
        }
        if (round == depth) return {std::move(all), std::move(nets)};
        std::swap(nets, next);
    }
}

// Elements without a partner that are the same but for their names, by what is around them: first
// those that are the only ones at such a place, from the wide view to the narrow one
void Changes::pair_by_place(Side& a, Side& b, Nets& nets, bool by_names) const {
    const auto is_open = [](const Element& e) { return e.partner == kNone; };
    if (std::none_of(a.all.begin(), a.all.end(), is_open) ||
        std::none_of(b.all.begin(), b.all.end(), is_open)) {
        return;
    }
    make_looks(a, b);
    size_t work = 0;
    static constexpr size_t kMostWork = 20'000'000; // elements that are looked at
    struct Group {
        std::vector<size_t> was, now;
    };
    // Returns how many were paired
    const auto step = [&](size_t depth, bool is_any) {
        work += (a.all.size() + b.all.size()) * (depth + 2);
        std::unordered_map<NodeId, NodeId> own, old;
        for (const auto& [x, y] : nets) own.emplace(x, x), old.emplace(y, x);
        std::unordered_map<std::uint64_t, size_t> numbers;
        std::vector<Group> groups;
        const auto add = [&](const Side& side, const std::unordered_map<NodeId, NodeId>& known,
                             std::vector<size_t> Group::*list) {
            const std::vector<std::uint64_t> places = places_of(side, known, depth).elements;
            for (size_t k = 0; k < side.all.size(); ++k) {
                if (!is_open(side.all[k])) continue;
                const auto [number, is_new] = numbers.emplace(places[k], groups.size());
                if (is_new) groups.emplace_back();
                (groups[number->second].*list).push_back(k);
            }
        };
        add(a, own, &Group::was);
        add(b, old, &Group::now);
        size_t n = 0;
        const auto take = [&](Group& group, size_t most) {
            if (group.was.size() > 1 ||
                group.now.size() > 1) { // (of parallel ones, those with the same names)
                std::unordered_map<string, size_t> names;
                for (size_t k : group.was) names.emplace(ascii_lower(a.all[k].line->name()), k);
                for (size_t k : group.now) {
                    const auto one = names.find(ascii_lower(b.all[k].line->name()));
                    if (most == 0 || one == names.end() || !is_open(a.all[one->second])) continue;
                    pair(a, one->second, b, k);
                    ++n, --most;
                }
            }
            for (size_t j = 0, k = 0; most > 0; ++n, --most) {
                while (!is_open(a.all[group.was[j]])) ++j;
                while (!is_open(b.all[group.now[k]])) ++k;
                pair(a, group.was[j], b, group.now[k]);
            }
        };
        const auto has_known_nets = [&](const Element& e) {
            return std::all_of(e.nodes->begin(), e.nodes->end(),
                               [&](NodeId node) { return own.count(node) != 0; });
        };
        for (Group& group : groups) {
            if (group.was.size() == 1 && group.now.size() == 1) take(group, 1);
        }
        if (n == 0) {
            for (Group& group : groups) {
                if (!group.was.empty() && has_known_nets(a.all[group.was.front()])) {
                    take(group, std::min(group.was.size(), group.now.size()));
                }
            }
        }
        if (n == 0 && is_any) {
            for (Group& group : groups) {
                if (n == 0 && !group.was.empty() && group.was.size() == group.now.size()) {
                    take(group, 1); // (one like the other)
                }
            }
        }
        if (n != 0) nets = match_nets(a, b, true, by_names);
        return n;
    };
    for (size_t depth : {5, 2, 1, 0}) {
        while (work < kMostWork && (step(depth, false) != 0 || step(depth, depth != 0) != 0)) {
        }
    }
}

// One that is gone and one that is new, of one kind and between the same nets: it has another name
// and is different too
void Changes::pair_by_nets(Side& a, Side& b, const Nets& nets) {
    const auto place_of = [](const Element& e, const auto& net_of) {
        std::vector<std::uint64_t> pins;
        for (NodeId node : *e.nodes) pins.push_back(net_of(node));
        if (e.callee != nullptr) {
            // (another cell can have its pins in another order)
            std::sort(pins.begin(), pins.end());
        } else if (can_turn(e) && pins[0] > pins[end_of_channel(e)]) {
            std::swap(pins[0], pins[end_of_channel(e)]);
        }
        string place(e.kind);
        for (std::uint64_t pin : pins) place += " " + std::to_string(pin);
        return place;
    };
    std::unordered_map<string, std::vector<size_t>> places;
    std::unordered_map<NodeId, NodeId> old;
    for (const auto& [x, y] : nets) old.emplace(y, x);
    for (size_t k = a.all.size(); k-- > 0;) {
        const Element& e = a.all[k];
        if (e.partner == kNone && std::all_of(e.nodes->begin(), e.nodes->end(),
                                              [&](NodeId node) { return nets.count(node) != 0; })) {
            places[place_of(e, [](NodeId node) { return node; })].push_back(k);
        }
    }
    if (places.empty()) return;
    for (size_t k = 0; k < b.all.size(); ++k) {
        const Element& e = b.all[k];
        if (e.partner != kNone || !std::all_of(e.nodes->begin(), e.nodes->end(),
                                               [&](NodeId node) { return old.count(node) != 0; })) {
            continue;
        }
        const auto one = places.find(place_of(e, [&](NodeId node) { return old.at(node); }));
        if (one == places.end() || one->second.empty()) continue;
        pair(a, one->second.back(), b, k);
        one->second.pop_back();
    }
}

// Elements belong together by their names. But some netlisters number all of them anew, and then a
// name tells nothing: the same goes for the nets. So there are three ways, and that counts which
// leaves less that is different
Changes::Nets Changes::match(Side& a, Side& b) const {
    // An element that is different costs two. One with another name costs one, and so does one that
    // has only other values: where a device gets wider and a new one like it stands beside it, both
    // have the names that they should have
    const auto cost_of = [&](const Nets& nets) {
        size_t cost = 2 * (a.all.size() + b.all.size());
        for (const Element& y : b.all) {
            if (y.partner == kNone) continue;
            const Element& x = a.all[y.partner];
            const bool is_same = is_same_device(x, y),
                       has_name = equals_ignore_case(y.line->name(), x.line->name()),
                       has_nets =
                           (is_same || has_name) && pin_differences(a, b, x, y, nets).empty();
            cost -= is_same && has_nets ? 3 + has_name : has_nets ? 3 : 1 + has_name;
        }
        return cost;
    };
    std::vector<Element> best_a, best_b;
    Nets best;
    size_t least = kNone;
    const auto keep = [&](Nets nets) {
        const size_t cost = cost_of(nets);
        if (cost >= least) return;
        least = cost, best = std::move(nets), best_a = a.all, best_b = b.all;
    };
    const auto clear = [&] {
        for (Side* side : {&a, &b}) {
            for (Element& e : side->all) e.partner = kNone;
        }
    };

    pair_by_name(a, b);
    Nets nets = match_nets(a, b, true, true);
    pair_by_place(a, b, nets, true);
    keep(match_nets(a, b, true, true));
    const size_t elements = a.all.size() + b.all.size();
    if (least >= 4 && (elements < 50'000 || least * 20 > elements)) {
        keep(match_nets(a, b, false, true));
        for (const bool by_names : {true, false}) {
            clear();
            nets = match_nets(a, b, false, by_names);
            pair_by_place(a, b, nets, by_names);
            pair_by_name(a, b);
            keep(match_nets(a, b, true, true));
            if (least < 4) break;
        }
    }
    a.all = std::move(best_a);
    b.all = std::move(best_b);
    pair_by_nets(a, b, best);
    return best;
}

string Changes::pin_name(const Element& e, size_t pin) {
    return Navigator::pin_name(*e.line, e.kind, pin, e.nodes->size(), e.callee);
}

std::vector<PinRow> Changes::pin_differences(Side& a, Side& b, const Element& x, const Element& y,
                                             const Nets& nets) {
    const auto same = [&](NodeId p, NodeId q) {
        const auto one = nets.find(p);
        return p == kNoId || q == kNoId ? p == q : one != nets.end() && one->second == q;
    };
    // Drain and source, or the ends of a resistor, in the order that has less differences
    const bool can = can_turn(x) && can_turn(y) && x.nodes->size() == y.nodes->size();
    const size_t s = can ? end_of_channel(x) : 0;
    const auto both = [&](size_t j, size_t k) {
        return same((*x.nodes)[0], (*y.nodes)[j]) + same((*x.nodes)[s], (*y.nodes)[k]);
    };
    const bool is_turned = can && both(s, 0) > both(0, s);
    std::vector<PinRow> rows;
    for (const auto& [j, k] : pins(x, y)) {
        const size_t from = is_turned && k == 0 ? s : is_turned && k == s ? 0 : j;
        const NodeId was = from == kNone ? kNoId : (*x.nodes)[from],
                     now = k == kNone ? kNoId : (*y.nodes)[k];
        if (from != kNone && k != kNone && same(was, now)) continue;
        const auto one = nets.find(was);
        const bool has_other_name = one != nets.end() && !have_same_name(a, was, b, one->second);
        rows.push_back({{k != kNone ? pin_name(y, k) : pin_name(x, from),
                         from == kNone ? "" : name(a, was), k == kNone ? "" : name(b, now)},
                        has_other_name ? name(b, one->second) : ""});
    }
    return rows;
}

// ---------------------------------------------------------------------------------------- the
// answer

// `nch_18_mac w=2u l=1u`
string Changes::about(const Element& e) {
    string text = e.of;
    size_t n = 0;
    for (const Written& w : values_of(*e.line, e.of)) {
        if (!is_layout(w.name) && !(is_one(w.name) && w.key == "1") && n++ < 8) {
            text += (text.empty() ? "" : " ") + w.name + "=" + w.text;
        }
    }
    return text;
}

void Changes::write_place(JsonWriter& out, const Navigator& in, size_t definition) const {
    const Definition& one = in.definitions_[definition];
    out.string("cell", in.name_of(in.circuit_.cells[one.cell]));
    out.number("definition", definition);
    out.string("path", one.path);
    out.number("copies", one.is_used ? one.copies : 0);
}

// `in`: the version that has the element
void Changes::write_change(JsonWriter& out, const Change& row, Side& in) const {
    const Element& e = row.now != nullptr ? *row.now : *row.was;
    out.begin_object();
    out.string("is", row.is);
    out.string("element", e.line->name());
    out.string("kind", e.kind);
    out.string("about", about(e));
    if (row.now != nullptr) now_.write_place(out, e.line->file, e.line->name_span().line);
    if (row.now != nullptr && row.was != nullptr) {
        if (row.was->line->name() != e.line->name()) out.string("was", row.was->line->name());
        if (!equals_ignore_case(row.was->of, e.of) || row.was->kind != e.kind) {
            out.key("of");
            out.begin_array();
            out.string(row.was->of);
            out.string(e.of);
            out.end_array();
        }
    }
    write(out, "values", row.values);
    if (!row.pins.empty()) {
        out.key("pins");
        out.begin_array();
        for (const PinRow& pin : row.pins) {
            out.begin_array();
            for (const string& text : pin.row) out.string(text);
            if (!pin.is_now.empty()) out.string(pin.is_now);
            out.end_array();
        }
        out.end_array();
    }
    if (row.with_layout) out.boolean("layout", true);
    static constexpr size_t kMostPins =
        8; // (of a block with more of them nobody reads them in a list)
    if ((row.was == nullptr || row.now == nullptr) && e.nodes->size() <= kMostPins) {
        out.key("on");
        out.begin_array();
        for (size_t k = 0; k < e.nodes->size(); ++k) {
            const NodeId node = (*e.nodes)[k];
            out.begin_array();
            out.string(pin_name(e, k));
            out.string(node == kNoId ? "" : name(in, node));
            out.end_array();
        }
        out.end_array();
    }
    if (row.was == nullptr) {
        out.key("given");
        out.begin_object();
        for (const Written& w : values_of(*e.line, e.of)) {
            if (!is_layout(w.name)) out.string(w.name, w.text);
        }
        out.end_object();
    }
    out.end_object();
}

// A block that had a cell which is gone now has one that is new: the cell has another name
void Changes::find_renamed(const string& was, const string& now) {
    const auto old = was_places_.find(ascii_lower(was)), next = now_places_.find(ascii_lower(now));
    if (old == was_places_.end() || next == now_places_.end()) return;
    if (now_places_.count(ascii_lower(was)) == 0 && was_places_.count(ascii_lower(now)) == 0) {
        renamed_.emplace(next->second, old->second);
    }
}

bool Changes::has_same_pins(const SubcktDef* was, const SubcktDef* now) {
    if (was == nullptr || now == nullptr) return was == now;
    if (const auto known = alike_.find(was); known != alike_.end() && known->second == now) {
        return true;
    }
    const auto names = [](const SubcktDef& def) {
        std::vector<string_view> all;
        for (Span port : def.def->ports) all.push_back(text_of(def.file->text, port));
        return all;
    };
    if (!are_same(names(*was), names(*now))) return false;
    alike_[was] = now;
    return true;
}

// Whether the elements of a cell are the same one by one, on the same nets, and so is all else in
// it. Most cells are like that, and it is quick to see. (false: nothing may be different all the
// same)
bool Changes::is_untouched(const Side& a, const Side& b) {
    const Cell &was = a.cell, &now = b.cell;
    if (!has_same_globals_ || a.all.size() != b.all.size() || a.ports != b.ports ||
        was.ports != now.ports || (was.def == nullptr) != (now.def == nullptr)) {
        return false;
    }
    if (!was.inner_nodes.empty() || !now.inner_nodes.empty()) return false; // (nets of cells below)
    if (!equals_ignore_case(was_.name_of(was), now_.name_of(now)) ||
        !are_same(was.nodes, now.nodes) || !are_same(was.port_names, now.port_names) ||
        !has_same_pins(was.def, now.def)) {
        return false;
    }
    for (size_t k = 0; k < a.all.size(); ++k) {
        const Element &x = a.all[k], &y = b.all[k];
        if (x.kind != y.kind || *x.nodes != *y.nodes || !equals_ignore_case(x.of, y.of) ||
            !has_same_pins(x.callee, y.callee) || !is_same_text(*x.line, *y.line)) {
            return false;
        }
    }
    bool with_layout = false;
    return differences(defaults_of(was), defaults_of(now), with_layout).empty();
}

bool Changes::compare(size_t was, size_t now, JsonWriter& out) {
    Side a = read(was_, was_.circuit_.cells[was_.definitions_[was].cell]),
         b = read(now_, now_.circuit_.cells[now_.definitions_[now].cell]);
    if (is_untouched(a, b)) return false;
    pair_ports(a, b);
    const Nets nets = match(a, b);
    std::vector<Change> rows;
    for (const Element& y : b.all) {
        if (y.partner == kNone) {
            rows.push_back({"new", &y, nullptr, {}, {}, false});
            continue;
        }
        const Element& x = a.all[y.partner];
        const bool is_renamed = !equals_ignore_case(x.line->name(), y.line->name()),
                   is_other = !equals_ignore_case(x.of, y.of) || x.kind != y.kind;
        bool with_layout = false;
        std::vector<Row> values;
        if (!is_same_text(*x.line, *y.line)) {
            values = differences(values_of(*x.line, x.of), values_of(*y.line, y.of), with_layout);
        }
        const std::vector<PinRow> ends = pin_differences(a, b, x, y, nets);
        if (is_other && x.callee != nullptr && y.callee != nullptr) find_renamed(x.of, y.of);
        const bool is_same = !is_other && values.empty() && ends.empty();
        if (!is_same || is_renamed || with_layout) {
            rows.push_back(
                {is_same && is_renamed ? "renamed" : "changed", &y, &x, values, ends, with_layout});
        }
    }
    for (const Element& x : a.all) {
        if (x.partner == kNone) rows.push_back({"gone", nullptr, &x, {}, {}, false});
    }

    std::vector<string> added, gone;
    std::vector<Row> renamed;
    bool is_order_new = false;
    size_t last = 0;
    for (const auto& [j, k] : port_pairs_) {
        const string old = j == kNone ? "" : string(was_.port_name(a.cell, j)),
                     next = k == kNone ? "" : string(now_.port_name(b.cell, k));
        if (j == kNone) {
            added.push_back(next);
        } else if (k == kNone) {
            gone.push_back(old);
        } else {
            if (!equals_ignore_case(old, next)) renamed.push_back({"", old, next});
            is_order_new = is_order_new || j < last;
            last = j;
        }
    }
    bool with_layout = false;
    const std::vector<Row> defaults =
        differences(defaults_of(a.cell), defaults_of(b.cell), with_layout);
    const string old_name = was_.name_of(a.cell), new_name = now_.name_of(b.cell);
    const bool is_renamed = !equals_ignore_case(old_name, new_name);
    if (rows.empty() && added.empty() && gone.empty() && renamed.empty() && !is_order_new &&
        defaults.empty() && !is_renamed) {
        return false;
    }

    const auto is_real =
        [](const Change& row) { // (more than another name or other values of the layout)
            if (row.was == nullptr || row.now == nullptr || !row.values.empty() ||
                !row.pins.empty()) {
                return true;
            }
            return !equals_ignore_case(row.was->of, row.now->of) || row.was->kind != row.now->kind;
        };
    const bool is_itself =
        !added.empty() || !gone.empty() || !renamed.empty() || is_order_new || !defaults.empty();
    const size_t real =
        static_cast<size_t>(std::count_if(rows.begin(), rows.end(), is_real)) + is_itself;
    if (real != 0) changed_.emplace_back(now, real);

    out.begin_object();
    write_place(out, now_, now);
    if (is_renamed) out.string("was", old_name);
    out.string("wasPath", was_.definitions_[was].path);
    out.key("rows");
    out.begin_array();
    static constexpr size_t kMost = 1000; // (two files that have nothing to do with each other)
    for (size_t k = 0; k < rows.size() && k < kMost; ++k) {
        write_change(out, rows[k], rows[k].now != nullptr ? b : a);
    }
    out.end_array();
    out.number("count", rows.size());
    out.number("real", real);
    if (!added.empty() || !gone.empty() || !renamed.empty() || is_order_new) {
        out.key("ports");
        out.begin_object();
        const auto list = [&](const char* name, const std::vector<string>& names) {
            out.key(name);
            out.begin_array();
            for (const string& one : names) out.string(one);
            out.end_array();
        };
        list("new", added);
        list("gone", gone);
        write(out, "renamed", renamed);
        out.boolean("order", is_order_new);
        out.end_object();
    }
    write(out, "defaults", defaults);
    std::vector<Row> names;
    // (the pins of the cell are told above)
    std::unordered_set<NodeId> old = a.fixed, known = b.fixed;
    for (const auto& [x, y] : nets) {
        known.insert(y);
        if (old.insert(x).second && !have_same_name(a, x, b, y)) {
            names.push_back({"", name(a, x), name(b, y)});
        }
    }
    for (const Element& e : a.all) {
        for (NodeId node : *e.nodes) {
            if (node != kNoId && old.insert(node).second) names.push_back({"", name(a, node), ""});
        }
    }
    for (const Element& e : b.all) {
        for (NodeId node : *e.nodes) {
            if (node != kNoId && known.insert(node).second) {
                names.push_back({"", "", name(b, node)});
            }
        }
    }
    std::sort(names.begin(), names.end());
    static constexpr size_t kMostNets =
        20000; // (so many mean that they are not all: see ../sync.js)
    if (names.size() > kMostNets) names.resize(kMostNets);
    write(out, "nets", names);
    out.end_object();
    return true;
}

// The parameters of the top level, and its other commands: nets of all levels, analyses, measures,
// options, model cards, files with models. Not what is in a `.lib` section, unless the person
// writes that file
void Changes::write_lines(JsonWriter& out) const {
    struct Lines {
        std::vector<Written> params;
        std::vector<std::pair<string, string>> lines; // (text, key)
    };
    const auto read = [this](const Navigator& in) {
        Lines all;
        const Session& session = in.session_;
        const auto add = [&](const string& text) { all.lines.emplace_back(text, key_of(text)); };
        std::vector<const SourceFile*> files{session.deck().files.front().get()};
        std::unordered_set<const SourceFile*> own{files.front()};
        for (size_t k = 0; k < files.size(); ++k) {
            for (const Include& one : files[k]->root.includes) {
                const IncludeResult& to = session.deck().includes[one.request];
                const SourceFile* file = to.ok() ? session.deck().files[to.file].get() : nullptr;
                const string path = file != nullptr ? file->path : to.path,
                             section = file != nullptr ? file->section : to.section;
                add((section.empty() ? ".include " : ".lib ") + path.substr(path.rfind('/') + 1) +
                    (section.empty() ? "" : " " + section));
                if (file != nullptr &&
                    (section.empty() || written_.count(one_spelling(file->path)) != 0) &&
                    own.insert(file).second) {
                    files.push_back(file);
                }
            }
        }
        const Level& level = session.netlist().top;
        Level mine; // (of the lists that are read below)
        for (const auto& p : level.params) {
            if (own.count(p.file) != 0) mine.params.push_back(p);
        }
        for (const auto& f : level.functions) {
            if (own.count(f.file) != 0) mine.functions.push_back(f);
        }
        add_params_of(mine, all.params);
        for (const auto& o : level.options) {
            if (own.count(o.file) != 0) {
                add(".option " + string(o.text(o->name)) +
                    (o->value.is_set() ? "=" + one_line(o.text(o->value.text()), false) : ""));
            }
        }
        for (const auto& g : level.globals) {
            if (own.count(g.file) != 0) add(".global " + string(g.text(*g)));
        }
        for (const string& name : in.comment_globals_) add(".global " + name); // (`*.GLOBAL`)
        const auto add_voltages = [&](const char* name,
                                      const std::vector<Item<NodeVoltage>>& list) {
            for (const auto& v : list) {
                if (own.count(v.file) != 0) {
                    add(string(name) + " v(" + string(v.text(v->node)) +
                        ")=" + one_line(v.text(v->value.text()), false));
                }
            }
        };
        add_voltages(".ic", level.initial_conditions);
        add_voltages(".nodeset", level.nodesets);
        for (const auto& m : level.models) {
            if (own.count(m.file) == 0) continue;
            std::vector<Written> params;
            for (const KeyValue& p : m->params) {
                params.push_back({ascii_lower(m.text(p.key)),
                                  one_line(m.text(p.value.text()), false),
                                  key_of(p.value, m.text(p.value.text()))});
            }
            const string name = "model " + string(m.text(m->name));
            all.params.push_back({ascii_lower(name), string(m.text(m->type_text)),
                                  ascii_lower(m.text(m->type_text))});
            for (Written& p : params) {
                all.params.push_back(
                    {ascii_lower(name) + " " + p.name, std::move(p.text), std::move(p.key)});
            }
        }
        for (const auto& d : level.data) {
            if (own.count(d.file) == 0) continue;
            string key = ".data " + ascii_lower(d.text(d->name));
            for (Span name : d->params) key += " " + ascii_lower(d.text(name));
            char number[40];
            for (double x : d->numbers) {
                std::snprintf(number, sizeof number, " %.9g", x), key += number;
            }
            for (const Value& x : d->expressions) key += " " + key_of(x, d.text(x.text()));
            const size_t values = d->numbers.size() + d->expressions.size();
            all.lines.emplace_back(
                ".data " + string(d.text(d->name)) +
                    (values == 0 ? "" : " with " + std::to_string(values) + " values"),
                key);
        }
        Page page;
        page.limit = 1000;
        Analyses answer;
        QueryError error;
        if (query::analyses(session, page, answer, error)) {
            for (const AnalysisRow& row : answer.analyses.items) add(row.text);
            for (const MeasureRow& row : answer.measures.items) add(row.text);
            string text;
            char number[40];
            for (double t : answer.temperatures) {
                std::snprintf(number, sizeof number, " %.9g", t), text += number;
            }
            if (!text.empty()) add(".temp" + text);
        }
        return all;
    };
    const Lines was = read(was_), now = read(now_);
    bool with_layout = false;
    out.key("params");
    out.begin_array();
    for (const Row& row : differences(was.params, now.params, with_layout)) {
        out.begin_array();
        for (const string& text : row) out.string(text);
        out.end_array();
    }
    out.end_array();
    // Lines that are only in one version; two that start with the same words are one that was
    // changed
    const auto only = [](const Lines& a, const Lines& b) {
        std::multiset<string> keys;
        for (const auto& line : b.lines) keys.insert(line.second);
        std::vector<string> rows;
        for (const auto& line : a.lines) {
            const auto one = keys.find(line.second);
            if (one != keys.end()) {
                keys.erase(one);
            } else {
                rows.push_back(line.first);
            }
        }
        return rows;
    };
    const auto start =
        [](const string& line) { // `.lib models.l`, `.tran`, `.meas tran delay`, `.option reltol`
            const string text = ascii_lower(line);
            const auto is = [&](const char* name) {
                return text.compare(0, std::strlen(name), name) == 0;
            };
            const size_t words = is(".meas") ? 3
                                 : is(".lib") || is(".option") || is(".global") || is(".ic") ||
                                         is(".nodeset") || is(".data")
                                     ? 2
                                     : 1;
            size_t end = 0;
            for (size_t k = 0; k < words && end != string::npos; ++k) {
                end = text.find_first_of(" =", end + 1);
            }
            return text.substr(0, end);
        };
    std::vector<string> gone = only(was, now);
    out.key("lines");
    out.begin_array();
    const auto row = [&](const string& old, const string& next) {
        out.begin_array();
        out.string(old);
        out.string(next);
        out.end_array();
    };
    for (const string& next : only(now, was)) {
        const auto old = std::find_if(gone.begin(), gone.end(),
                                      [&](const string& one) { return start(one) == start(next); });
        row(old == gone.end() ? "" : *old, next);
        if (old != gone.end()) gone.erase(old);
    }
    for (const string& old : gone) row(old, "");
    out.end_array();
}

// A block in the drawing says how much is different inside of it, however far below
void Changes::write_inside(JsonWriter& out) const {
    const std::vector<Definition>& all = now_.definitions_;
    std::unordered_map<const SubcktDef*, size_t> numbers;
    for (size_t k = 0; k < all.size(); ++k) {
        numbers.emplace(now_.circuit_.cells[all[k].cell].def, k);
    }
    // of each cell: those that have a block with it
    std::vector<std::vector<size_t>> users(all.size());
    for (size_t k = 0; k < all.size(); ++k) {
        for (const Call& call : now_.circuit_.cells[all[k].cell].calls) {
            const auto one = numbers.find(now_.circuit_.cells[call.cell].def);
            if (one != numbers.end() &&
                (users[one->second].empty() || users[one->second].back() != k)) {
                users[one->second].push_back(k);
            }
        }
    }
    std::vector<size_t> sum(all.size()), seen(all.size());
    size_t work = 0, round = 0;
    static constexpr size_t kMostWork =
        50'000'000; // (two netlists that have nothing to do with each other)
    for (const auto& [cell, count] : changed_) {
        std::vector<size_t> open{cell};
        seen[cell] = ++round;
        while (!open.empty() && work < kMostWork) {
            const size_t k = open.back();
            open.pop_back();
            sum[k] += count;
            work += users[k].size() + 1;
            for (size_t user : users[k]) {
                if (std::exchange(seen[user], round) != round) open.push_back(user);
            }
        }
    }
    out.key("inside");
    out.begin_object();
    for (size_t k = 0; k < all.size(); ++k) {
        const Cell& cell = now_.circuit_.cells[all[k].cell];
        if (sum[k] != 0 && cell.def != nullptr) out.number(now_.name_of(cell), sum[k]);
    }
    out.end_object();
}

string Changes::answer() {
    // (a netlist of definitions alone has no top level)
    const auto is_there = [](const Navigator& in, size_t k) {
        return in.circuit_.cells[in.definitions_[k].cell].def != nullptr ||
               in.session_.root_kind() != RootKind::None;
    };
    // (a name can be defined inside of several cells)
    const auto places = [&](const Navigator& in, std::unordered_map<string, size_t>& all) {
        std::vector<string> names;
        for (size_t k = 0; k < in.definitions_.size(); ++k) {
            const string name = ascii_lower(in.name_of(in.circuit_.cells[in.definitions_[k].cell]));
            names.push_back(name);
            if (!is_there(in, k)) continue;
            for (size_t n = 2; !all.emplace(names.back(), k).second; ++n) {
                names.back() = name + "#" + std::to_string(n);
            }
        }
        return names;
    };
    places(was_, was_places_);
    const std::vector<string> names = places(now_, now_places_);
    // The only top cell can have a new name
    const auto lone_top = [](const Navigator& in,
                             const std::unordered_map<string, size_t>& others) {
        size_t lone = kNone;
        for (CellId k : in.tops_) {
            if (others.count(ascii_lower(in.name_of(in.circuit_.cells[k]))) != 0) continue;
            if (lone != kNone) return kNone;
            lone = in.definition_of_[k];
        }
        return lone;
    };
    if (was_.session_.root_kind() == RootKind::None &&
        now_.session_.root_kind() == RootKind::None) {
        const size_t was = lone_top(was_, now_places_), now = lone_top(now_, was_places_);
        if (was != kNone && now != kNone) renamed_.emplace(now, was);
    }
    JsonWriter out;
    out.begin_object();
    out.string("file", was_.usual_path(was_.session_.deck().files.front()->path));
    out.key("cells");
    out.begin_array();
    std::vector<size_t> added;
    std::vector<bool> is_known(was_.definitions_.size(), false);
    size_t same = 0;
    for (size_t k = 0; k < now_.definitions_.size();
         ++k) { // (the callers first: they tell which cell has a new name)
        if (!is_there(now_, k)) continue;
        const auto one = was_places_.find(names[k]);
        const auto renamed = renamed_.find(k);
        const size_t was = one != was_places_.end()    ? one->second
                           : renamed != renamed_.end() ? renamed->second
                                                       : kNone;
        if (was == kNone || is_known[was]) {
            added.push_back(k);
            continue;
        }
        is_known[was] = true;
        same += !compare(was, k, out);
    }
    out.end_array();
    out.key("new");
    out.begin_array();
    for (size_t k : added) {
        out.begin_object();
        write_place(out, now_, k);
        out.end_object();
    }
    out.end_array();
    out.key("gone");
    out.begin_array();
    for (size_t k = 0; k < is_known.size(); ++k) {
        if (is_known[k] || !is_there(was_, k)) continue;
        out.begin_object();
        write_place(out, was_, k);
        out.end_object();
    }
    out.end_array();
    out.number("same", same);
    write_inside(out);
    write_lines(out);
    out.end_object();
    return out.take();
}

string changes(const Navigator& was, const Navigator& now, const Texts& texts) {
    return Changes(was, now, texts).answer();
}

} // namespace spice::view
