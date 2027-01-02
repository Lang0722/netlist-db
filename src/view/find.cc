// Finds what has a name, or a path as it is copied from another tool: `x1.x2.m3` of HSPICE,
// `/I1/I2/M3` of Virtuoso, `X1/X2/M3` of Calibre, `v(x1.out)`.
#include <algorithm>
#include <tuple>

#include "spice/netlist.h"
#include "text/chars.h"
#include "view/navigator.h"

namespace spice::view {

using std::size_t;
using std::string;
using std::string_view;

namespace {

bool is_pattern(string_view text) { return text.find_first_of("*?") != string_view::npos; }

// `*` stands for any text, `?` for one character
bool fits(string_view name, string_view pattern) {
    size_t n = 0, p = 0, star = string_view::npos, from = 0;
    while (n < name.size()) {
        if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            from = n;
        } else if (p < pattern.size() &&
                   (pattern[p] == '?' || ascii_lower(pattern[p]) == ascii_lower(name[n]))) {
            ++n, ++p;
        } else if (star != string_view::npos) {
            p = star + 1;
            n = ++from;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

// A netlister puts the letter of the element before the name: `I3` of the schematic is `XI3` here,
// `M1` is `MM1` or stays `M1`
bool has_letter(string_view name) {
    return name.size() > 1 &&
           string_view("xmrcdqlvieghfkj").find(ascii_lower(name[0])) != string_view::npos;
}

constexpr int kNoFit = 99;

// How well `name` fits `text` (in lower case): 0 is the name itself
int fit(string_view name, string_view text) {
    if (is_pattern(text)) {
        return fits(name, text) ? 0 : has_letter(name) && fits(name.substr(1), text) ? 1 : kNoFit;
    }
    if (name.size() < text.size()) {
        return has_letter(text) && same_name(name, text.substr(1)) ? 1 : kNoFit;
    }
    int best = kNoFit;
    for (size_t k = 0; k + text.size() <= name.size(); ++k) {
        size_t n = 0;
        while (n < text.size() && ascii_lower(name[k + n]) == text[n]) ++n;
        if (n < text.size()) continue;
        const bool is_end = k + n == name.size();
        if (k == 0) return is_end ? 0 : 2;
        const bool is_start =
            !is_ascii_letter(name[k - 1]) || !is_ascii_letter(name[k]); // of a word
        best = std::min(best, k == 1 && has_letter(name) ? (is_end ? 1 : 3) : is_start ? 4 : 5);
    }
    return best;
}

bool is_instance(string_view name, string_view text) {
    if (is_pattern(text)) return fit(name, text) != kNoFit;
    return same_name(name, text) || (has_letter(name) && same_name(name.substr(1), text)) ||
           (has_letter(text) && same_name(name, text.substr(1)));
}

std::vector<string_view> parts_of(string_view text) {
    const char mark = text.find('/') != string_view::npos ? '/' : '.';
    std::vector<string_view> parts;
    for (bool is_last = false; !is_last;) {
        const string_view part = text.substr(0, text.find(mark));
        is_last = part.size() == text.size();
        text.remove_prefix(std::min(text.size(), part.size() + 1));
        if (!part.empty()) {
            parts.push_back(part);
        } else if (is_last && !parts.empty()) {
            parts.push_back("*"); // `x1.`: all that is in it
        }
    }
    return parts;
}

} // namespace

class Finder {
  public:
    Finder(Navigator& in, size_t most) : in_(in), circuit_(in.circuit_), most_(most) {}

    void find(string text, string_view here) {
        text = ascii_lower(string(trim(text)));
        // `v(x1.out)`, as an output line or a waveform has it
        if (const size_t open = text.find('(');
            open != string::npos && open > 0 && open < 6 && text.back() == ')') {
            text = text.substr(open + 1, text.size() - open - 2);
        }
        if (text.empty()) return;
        const std::vector<string_view> parts = parts_of(text);
        const bool has_mark = text.find_first_of("./") != string::npos;
        // A path can come from a testbench around this netlist, or from a block in it: it is tried
        // in each cell, then without its first names. (A top cell has its name as the first one
        // here.)
        for (size_t k = 0;
             has_mark && total_ == 0 && k < parts.size() && (k == 0 || k + 1 < parts.size()); ++k) {
            const std::vector<string_view> rest(parts.begin() + static_cast<std::ptrdiff_t>(k),
                                                parts.end());
            steps_ = 0;
            for (size_t d = 0; d < in_.definitions_.size(); ++d) {
                const Definition& one = in_.definitions_[d];
                const Cell& cell = circuit_.cells[one.cell];
                if (!one.is_used && total_ != 0) break;
                order_ = d;
                if (rest.size() > 1) down(one.cell, one.path, rest, 0);
                if (is_top(one) && equals_ignore_case(rest[0], in_.name_of(cell))) {
                    if (rest.size() == 1) {
                        add(0, Hit::CellKind, one.cell, 0, one.path);
                    } else {
                        down(one.cell, one.path, rest, 1);
                    }
                }
            }
        }
        if (total_ == 0) everywhere(text, here);
        if (total_ == 0 && has_mark && parts.size() == 1) {
            everywhere(parts[0], here); // (`/I0` of Virtuoso: a path of one name)
        }
    }

    string answer() {
        keep();
        JsonWriter out;
        out.begin_object();
        out.number("total", total_);
        out.key("rows");
        out.begin_array();
        for (const Hit& hit : hits_) write(out, hit);
        out.end_array();
        out.end_object();
        return out.take();
    }

  private:
    struct Hit {
        enum Kind { CellKind, Block, NetKind, DeviceKind };
        int fit = 0;
        bool is_here = false; // in the level that is open
        Kind kind = CellKind;
        size_t order = 0; // of its definition: level by level
        size_t item = 0;  // the number of the call, the device or the node
        CellId cell = 0;  // that holds it
        string path;      // of the level, or of the first instance of a cell
        auto key() const { return std::make_tuple(fit, !is_here, kind, order, item); }
        bool operator<(const Hit& other) const { return key() < other.key(); }
    };

    // Whether paths start with the name of this cell
    bool is_top(const Definition& one) const {
        return std::find(in_.tops_.begin(), in_.tops_.end(), one.cell) != in_.tops_.end() ||
               (!one.path.empty() && one.path.back() == ')');
    }

    void add(int fit, Hit::Kind kind, CellId cell, size_t item, const string& path,
             bool is_here = false) {
        ++total_;
        Hit hit{fit, is_here, kind, order_, item, cell, ""};
        if (is_full_ && !(hit < hits_.back())) return;
        hit.path = path;
        hits_.push_back(std::move(hit));
        if (hits_.size() >= 4 * most_ + 64) keep();
    }

    void keep() { // the best ones, in their order
        std::sort(hits_.begin(), hits_.end());
        if (hits_.size() > most_) hits_.resize(most_);
        is_full_ = hits_.size() == most_;
    }

    // What `text` fits in one level
    void level(CellId id, const string& path, string_view text, bool is_here) {
        const Cell& cell = circuit_.cells[id];
        for (size_t k = 0; k < cell.calls.size(); ++k) {
            const int f = fit(cell.calls[k].name(), text);
            if (f != kNoFit) {
                add(f, in_.devices_.kind_of(cell.calls[k]).empty() ? Hit::Block : Hit::DeviceKind,
                    id, k, path, is_here);
            }
        }
        size_t number = cell.calls.size(); // (devices are counted after the calls)
        for_each_list(cell, [&](const auto& list) {
            for (const auto& device : list) {
                const int f = fit(device.name(), text);
                if (f != kNoFit) {
                    add(f,
                        in_.devices_.kind_of(device) == "instance" ? Hit::Block : Hit::DeviceKind,
                        id, number, path, is_here);
                }
                ++number;
            }
        });
        const size_t shared = circuit_.shared_nodes.size();
        for (size_t k = 0; k < cell.ports + cell.nodes.size(); ++k) {
            const int f =
                fit(k < cell.ports ? in_.port_name(cell, k) : cell.nodes[k - cell.ports], text);
            if (f != kNoFit) add(f, Hit::NetKind, id, shared + k, path, is_here);
        }
    }

    // The instances that the names from `k` on lead to, and what the last one fits there
    void down(CellId id, const string& path, const std::vector<string_view>& parts, size_t k) {
        if (k + 1 == parts.size()) {
            for (size_t n = 0; n < circuit_.shared_nodes.size(); ++n) {
                if (is_shared(n, parts[k]) && has(id, n)) add(0, Hit::NetKind, id, n, path);
            }
            return level(id, path, parts[k], false);
        }
        for (const Call& call : circuit_.cells[id].calls) {
            if (++steps_ > 5'000'000 || total_ > 5000) return;
            if (is_instance(call.name(), parts[k])) {
                down(call.cell, path + (path.empty() ? "" : ".") + string(call.name()), parts,
                     k + 1);
            }
        }
    }

    void everywhere(string_view text, string_view here) {
        Place at;
        const bool has_here = in_.find_place(here, at);
        const size_t open = has_here ? in_.definition_of_[in_.id_of(*at.cell)] : 0;
        for (size_t d = 0; d < in_.definitions_.size(); ++d) {
            const Definition& one = in_.definitions_[d];
            order_ = d;
            const Cell& cell = circuit_.cells[one.cell];
            if (cell.def != nullptr) {
                const int f = fit(in_.name_of(cell), text);
                if (f != kNoFit) add(f, Hit::CellKind, one.cell, 0, one.path);
            }
            const bool is_here = has_here && d == open;
            level(one.cell, is_here ? at.path : one.path, text, is_here);
        }
        order_ = 0; // the ground and the global nets, in the first level that has them
        for (size_t k = 0; k < circuit_.shared_nodes.size(); ++k) {
            const int f = is_shared(k, text) ? 0
                          : k == 0           ? kNoFit
                                             : fit(circuit_.shared_nodes[k], text);
            if (f == kNoFit) continue;
            const auto one = std::find_if(in_.definitions_.begin(), in_.definitions_.end(),
                                          [&](const Definition& d) { return has(d.cell, k); });
            if (one != in_.definitions_.end()) add(f, Hit::NetKind, one->cell, k, one->path);
        }
    }

    // Whether this is the name of a net that all levels share: the ground has more than one
    bool is_shared(size_t k, string_view text) const {
        return k == 0 ? is_ground_name(text) : same_name(circuit_.shared_nodes[k], text);
    }
    bool has(CellId id, size_t shared) const {
        bool is_on = false;
        in_.devices_.for_each_part(
            circuit_.cells[id],
            [&](const ElementLine&, const std::vector<NodeId>& nodes, string_view) {
                is_on = is_on || std::find(nodes.begin(), nodes.end(),
                                           static_cast<NodeId>(shared)) != nodes.end();
            });
        return is_on;
    }

    void write(JsonWriter& out, const Hit& hit) const {
        const Cell& cell = circuit_.cells[hit.cell];
        const Definition& holder = in_.definitions_[in_.definition_of_[hit.cell]];
        out.begin_object();
        out.string("path", hit.path);
        out.string("cell", in_.name_of(cell)); // (of a cell itself: its name)
        out.number("copies", holder.copies);
        if (hit.kind == Hit::CellKind) {
            out.string("kind", "cell");
            out.string("name", in_.name_of(cell));
            out.number("mosfets", in_.below_[hit.cell]);
        } else if (hit.kind == Hit::NetKind) {
            out.string("kind", "net");
            out.string("name", in_.net_name(cell, static_cast<NodeId>(hit.item)));
        } else if (hit.item < cell.calls.size()) {
            const Call& call = cell.calls[hit.item];
            const string_view kind = in_.devices_.kind_of(call);
            out.string("kind", kind.empty() ? "block" : kind);
            out.string("name", call.name());
            out.string("of", in_.name_of(circuit_.cells[call.cell]));
        } else {
            const Device& device = device_at(cell, hit.item - cell.calls.size());
            const string_view kind = in_.devices_.kind_of(device);
            out.string("kind", kind == "instance" ? "block" : kind);
            out.string("name", device.name());
            out.string(
                "of", device.model == kNoId ? "" : without_bin(circuit_.models[device.model].name));
        }
        out.end_object();
    }

    Navigator& in_;
    const Circuit& circuit_;
    const size_t most_;
    std::vector<Hit> hits_;
    bool is_full_ = false; // the last one of `hits_` is the worst that counts
    size_t total_ = 0, order_ = 0, steps_ = 0;
};

string Navigator::find(string_view text, size_t most, string_view here) {
    Finder finder(*this, std::max<size_t>(most, 1));
    finder.find(string(text), here);
    return finder.answer();
}

} // namespace spice::view
