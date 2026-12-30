// What looks like a mistake, in the words of a circuit designer: what the simulator refuses, and
// what is connected in a way that it cannot work. A cell is checked once, not for each instance.
// What an operating point shows is another thing in each instance: so that is looked at for each question.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <unordered_set>

#include "match.h"
#include "navigator.h"
#include "query/element.h"
#include "query/show.h"
#include "results.h"
#include "spice/netlist.h"
#include "text/chars.h"

namespace view {

using namespace spice;
using namespace spice::query;
using std::size_t;
using std::string;
using std::string_view;

namespace {

// `"a" is not there` without the backticks that a message has around names, and without what it
// says of the instance paths of a netlist of definitions
string plain(string text) {
    if (const size_t at = text.find(" (no instance path reaches"); at != string::npos) {
        const size_t end = text.find(')', at);
        if (end != string::npos) text.erase(at, end + 1 - at);
    }
    if (const size_t at = text.find(". Line: `"); at != string::npos) text.erase(at);
    text.erase(std::remove(text.begin(), text.end(), '`'), text.end());
    return text;
}

string list_of(const std::vector<string>& names, size_t most) {
    string text;
    for (size_t k = 0; k < names.size() && k < most; ++k) text += (k ? ", " : "") + names[k];
    return names.size() > most ? text + " and " + std::to_string(names.size() - most) + " more" : text;
}

// What a message says, without the place that it starts with: ``M3 in subckt a: m=0 is a multiplier of zero or less`` is
// `M3: m=0 is a multiplier of zero or less`. Empty: it is too long
string title_of(const string& message, const string& element) {
    if (message.empty()) return "";
    size_t start = 0;
    const size_t colon = message.find(": ");
    const string place = colon == string::npos ? "" : " " + message.substr(0, colon);
    if (place.find(" at the top level") != string::npos || place.find(" in subckt ") != string::npos) start = colon + 2;
    auto clause = [&](size_t from) {
        size_t end = message.size();
        for (const char* mark : {". ", ": ", "; ", " ("}) end = std::min(end, message.find(mark, from));
        return end;
    };
    size_t end = clause(start);
    if (message[std::min(start, message.size() - 1)] == '.' && end < message.size() && message[end] == ':') end = clause(end + 1); // `.ic v(a): no line …`
    string text = message.substr(start, end - start);
    if (text.size() < 4 || text.size() > 90) return "";
    if (start != 0 && !element.empty()) return element + ": " + text;
    text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
    return text;
}

} // namespace

class Checker {
  public:
    explicit Checker(Navigator& in) : in_(in), circuit_(in.circuit_) {
        for (size_t d = 0; d < in.definitions_.size(); ++d) places_.emplace(circuit_.cells[in.definitions_[d].cell].def, d);
        text();
        blocks_without_cell();
        models();
        name_from_above();
        for (size_t d = 0; d < in_.definitions_.size(); ++d) if (in_.definitions_[d].is_used) connections(d), matching(d);
    }

    // A level, and the definitions of the cells in it and below it, each with its first instance there and its copies
    struct Block { string path; std::map<size_t, Navigator::Below> cells; };
    string answer(const Block* block = nullptr) const { // null: all
        Found in_simulation;
        const string_view path = block != nullptr ? string_view(block->path) : string_view();
        if (in_.results_ != nullptr) saturation(*in_.results_, path, in_simulation), conducting_bulks(*in_.results_, path, in_simulation);
        std::array<size_t, 3> counts{}, written{};
        std::vector<const Check*> rows;
        const auto is_wanted = [&](size_t definition) { return block == nullptr || block->cells.count(definition) != 0; };
        for (const Found* found : {&found_, &std::as_const(in_simulation)}) {
            for (const auto& [definition, some] : found->counts) for (size_t k = 0; k < 3 && is_wanted(definition); ++k) counts[k] += some[k];
            for (const Check& check : found->rows) if (is_wanted(check.definition)) rows.push_back(&check);
        }
        std::stable_sort(rows.begin(), rows.end(), [](const Check* a, const Check* b) { return std::tie(a->level, a->kind) < std::tie(b->level, b->kind); });
        JsonWriter out;
        out.begin_object();
        static constexpr const char* kLevels[] = {"error", "warning", "note"};
        for (size_t k = 0; k < 3; ++k) out.number(string(kLevels[k]) + "s", counts[k]);
        out.key("rows");
        out.begin_array();
        for (const Check* check : rows) if (written[check->level]++ < kMost) write(out, *check, kLevels[check->level], block);
        out.end_array();
        out.end_object();
        return out.take();
    }

  private:
    static constexpr size_t kMost = 1000; // rows of a level
    static constexpr size_t kNowhere = ~size_t{0};
    enum Level : size_t { Error, Warning, Note };
    enum Kind { NoFile, NoCell, PinCount, NoModel, Size, NoDriver, OpenGate, OpenBulk, OpenInput, WrongBulk, BulkCurrent, Saturation, Matching, Text, OneEnd, Unused, Models };

    struct Check {
        Level level = Error;
        Kind kind = Text;
        string title, more;
        size_t definition = kNowhere; // of the level that has it
        string path;                  // that level, when it is not the first instance of the cell
        string element, net;
        const SourceFile* file = nullptr;
        std::uint32_t line = 0;
        Loc loc; // of a message of the loader
    };

    struct Found {
        std::vector<Check> rows; // the first ones of each level
        std::map<size_t, std::array<size_t, 3>> counts; // of all, by the definition
        std::array<size_t, 3> kept{};

        void add(Check check) {
            ++counts[check.definition][check.level];
            if (kept[check.level]++ < 20 * kMost) rows.push_back(std::move(check));
        }
    };
    void add(Check check) { found_.add(std::move(check)); }

    void write(JsonWriter& out, const Check& check, const char* level, const Block* block) const {
        out.begin_object();
        out.string("level", level);
        static constexpr const char* kKinds[] = {"no_file", "no_cell", "pin_count", "no_model", "size", "no_driver", "open_gate", "open_bulk", "open_input", "wrong_bulk", "bulk_current", "saturation", "matching", "text", "one_end", "unused", "models"};
        out.string("kind", kKinds[check.kind]);
        out.string("title", check.title);
        out.string("more", check.more);
        if (check.definition != kNowhere) {
            const Definition& one = in_.definitions_[check.definition];
            const Navigator::Below at = block != nullptr ? block->cells.at(check.definition) : Navigator::Below{one.cell, one.path, one.copies};
            out.number("definition", check.definition);
            out.string("cell", in_.name_of(circuit_.cells[one.cell]));
            out.string("path", check.path.empty() ? at.path : check.path);
            out.number("copies", at.copies);
        }
        if (!check.element.empty()) out.string("element", check.element);
        if (!check.net.empty()) out.string("net", check.net);
        if (check.file != nullptr) in_.write_place(out, check.file, check.line);
        else if (check.loc.line != 0) out.string("file", check.loc.file), out.number("line", check.loc.line);
        out.end_object();
    }

    size_t place_of(const SubcktDef* def) const {
        const auto place = places_.find(def);
        return place == places_.end() || !in_.definitions_[place->second].is_used ? kNowhere : place->second;
    }

    static bool has_line(const Cell& cell, const ElementLine* line) {
        bool has = std::any_of(cell.calls.begin(), cell.calls.end(), [&](const Call& call) { return call.line == line; });
        for_each_list(cell, [&](const auto& list) { has = has || std::any_of(list.begin(), list.end(), [&](const auto& one) { return one.line == line; }); });
        return has;
    }

    // The element that a problem is about. With `.if`, the first instance of a cell can be without it
    void set_element(Check& check, const ElabProblem& problem) const {
        const string name(problem.line->name());
        if (!has_line(circuit_.cells[in_.definitions_[check.definition].cell], problem.line)) {
            Place at; // (`problem.path`: `X1.X2.M3`)
            const size_t end = problem.path.size() - std::min(problem.path.size(), name.size() + 1);
            if (!in_.find_place(string_view(problem.path).substr(0, end), at) || !has_line(*at.cell, problem.line)) return;
            check.path = at.path;
        }
        check.element = name;
    }

    // ---- what the loader and the elaboration say
    void text() {
        std::map<std::tuple<string, string, std::uint32_t>, const ElabProblem*> problems;
        for (const ElabProblem& p : circuit_.problems) {
            if (p.file == nullptr || p.at.len == 0) continue;
            const Loc loc = in_.session_.loc(p.file, p.at.line);
            problems.emplace(std::make_tuple(string(kind_name(p.kind)), loc.file, loc.line), &p);
            if (p.kind == ElabProblem::Kind::NoBin) without_bin_.insert(p.line);
        }
        std::unordered_set<string> encrypted; // files
        for (const Diag& d : in_.session_.diagnostics()) {
            if (d.level == DiagLevel::Info || d.code == "unresolved_subckt" || d.code == "unresolved_model" || d.code == "port_count_mismatch") continue;
            // (`C1 a b $[cap_nmos] w=5u l=3u`: a netlist for LVS has the size in place of the value)
            if (in_.session_.root_kind() == RootKind::None && d.message.find("line has no value") != string::npos) continue;
            Check check;
            check.level = d.level == DiagLevel::Error ? Error : Note;
            check.more = plain(d.message);
            check.loc = d.loc;
            const auto one = problems.find({d.code, d.loc.file, d.loc.line});
            string element;
            if (one != problems.end()) {
                check.definition = place_of(one->second->def);
                if (check.definition == kNowhere) continue; // (in a cell that nothing uses)
                if (one->second->line != nullptr) {
                    element = string(one->second->line->name());
                    set_element(check, *one->second);
                }
            }
            const string at = " in line " + std::to_string(d.loc.line);
            if (d.code == "encrypted_block") { // (a PDK can have hundreds)
                if (!encrypted.insert(d.loc.file).second) continue;
                check.title = "The file " + d.loc.file.substr(d.loc.file.rfind('/') + 1) + " has encrypted text";
                check.more = "Only the simulator can read it. A cell or a model that is missing here can be in it.";
            } else if (d.code == "file_unreadable") {
                const size_t start = d.message.find('"'), end = d.message.find("\": ");
                const string path = start == string::npos || end == string::npos ? "" : d.message.substr(start + 1, end - start - 1);
                check.kind = NoFile;
                check.title = path.empty() ? "A file cannot be read" : "The file " + path.substr(path.rfind('/') + 1) + " is missing";
                check.more = "The netlist includes " + (path.empty() ? "it" : path) + ", but it cannot be read. What it defines is missing here.";
                has_all_files_ = false;
            } else if (d.code == "no_bin") {
                check.kind = Size;
                check.title = "The size of " + element + " fits no model";
            } else if (d.code == "duplicate_subckt") {
                check.title = "A cell is defined twice";
            } else if (d.code == "duplicate_element") {
                check.title = "Two elements have the name " + element;
            } else if (d.code == "undefined_param" || d.code == "value_error" || d.code == "undefined_function") {
                check.title = element.empty() ? "A value cannot be computed" + at : "A value of " + element + " cannot be computed";
            } else if (d.code == "syntax_error") {
                check.title = "The text" + at + " cannot be read";
            } else {
                check.title = title_of(check.more, element);
                if (check.title.empty()) check.title = "A problem" + at;
            }
            add(std::move(check));
        }
    }

    // X lines without a cell, by the name of the cell that is missing; and those with other pins than their cell
    void blocks_without_cell() {
        struct Missing { std::vector<string> names; Check check; };
        std::map<string, Missing> cells;
        const bool can_be_encrypted = in_.session_.netlist().has_encrypted;
        for (size_t d = 0; d < in_.definitions_.size(); ++d) {
            const Definition& one = in_.definitions_[d];
            if (!one.is_used) continue;
            for (const BlackBox& box : circuit_.cells[one.cell].black_boxes) {
                const string cell = box.model == kNoId ? "" : string(circuit_.models[box.model].name);
                if (in_.devices_.kind_of(box) != "instance") {
                    without_model_.insert(cell);
                    continue;
                }
                if (box.model != kNoId && circuit_.models[box.model].card != nullptr) continue; // (a Verilog-A module)
                Check check;
                check.definition = d;
                check.element = string(box.name());
                check.file = box.line->file;
                check.line = box.line->name_span().line;
                if (box.def != nullptr && box.def->def->ports.size() != box.nodes.size()) {
                    check.kind = PinCount;
                    check.title = check.element + " has " + counted(box.nodes.size(), "pin", "pins") + ", its cell has " + std::to_string(box.def->def->ports.size());
                    check.more = "The cell is " + cell + ". A simulator refuses such a line, so the block is drawn without its cell.";
                    add(std::move(check));
                    continue;
                }
                Missing& missing = cells[ascii_lower(cell)];
                if (missing.names.empty()) {
                    check.kind = NoCell;
                    if (can_be_encrypted && box.def == nullptr) check.level = Warning;
                    check.title = box.def != nullptr ? "The cell " + cell + " is inside itself" : "The cell " + cell + " is missing";
                    missing.check = std::move(check);
                }
                missing.names.push_back(string(box.name()));
            }
        }
        for (auto& [name, missing] : cells) {
            missing.check.more = list_of(missing.names, 3) + (missing.names.size() == 1 ? " uses it." : " use it.") + " The netlist does not define it" +
                                 (missing.check.level == Warning ? ", or only in its encrypted text" : "") + ", so nothing is known of its inside.";
            add(std::move(missing.check));
        }
    }

    // Device models. A netlist for LVS has none, so then it is a remark; when others are there, it is a mistake
    void models() {
        struct Missing { std::vector<string> names; Check check; };
        std::map<string, Missing> models;
        bool has_cards = false;
        for (size_t d = 0; d < in_.definitions_.size(); ++d) {
            if (!in_.definitions_[d].is_used) continue;
            for_each_list(circuit_.cells[in_.definitions_[d].cell], [&](const auto& list) {
                for (const auto& device : list) {
                    if (device.model == kNoId || device.line->kind() == RecordKind::SubcktCall || without_bin_.count(device.line) != 0) continue;
                    if (circuit_.models[device.model].card != nullptr) {
                        has_cards = true;
                        continue;
                    }
                    const string name(circuit_.models[device.model].name);
                    Missing& missing = models[ascii_lower(name)];
                    if (missing.names.empty()) {
                        missing.check.kind = NoModel;
                        missing.check.title = "The device model " + name + " is missing";
                        missing.check.definition = d;
                        missing.check.element = string(device.name());
                        missing.check.file = device.line->file;
                        missing.check.line = device.line->name_span().line;
                        without_model_.insert(name);
                    }
                    if (missing.names.size() < 100) missing.names.push_back(string(device.name()));
                }
            });
        }
        const bool can_be_encrypted = in_.session_.netlist().has_encrypted;
        if (has_cards && !can_be_encrypted) {
            for (auto& [name, missing] : models) {
                missing.check.more = list_of(missing.names, 3) + (missing.names.size() == 1 ? " uses it." : " use it.") + " Other models are there.";
                add(std::move(missing.check));
            }
            return;
        }
        if (without_model_.empty()) return;
        Check check;
        check.level = Note;
        check.kind = Models;
        check.title = "The netlist does not hold the models of its devices";
        check.more = list_of({without_model_.begin(), without_model_.end()}, 4) + (!has_all_files_ ? ". They may be in the file that is missing." : can_be_encrypted ? ". They may be in its encrypted text." : ". That is usual for a netlist for LVS. Only a simulation needs them.");
        add(std::move(check));
    }

    // The nets that a line above their cell names (`V1 Xb.vreg 0 1`)
    void name_from_above() {
        for (const Definition& one : in_.definitions_) {
            const Cell& cell = circuit_.cells[one.cell];
            const size_t first = circuit_.shared_nodes.size() + cell.ports + cell.nodes.size();
            for (size_t k = 0; one.is_used && k < cell.inner_nodes.size(); ++k) {
                const Net net = in_.home_of(one.cell, {}, static_cast<NodeId>(first + k));
                from_above_.insert({in_.definition_of_[in_.id_of(in_.cell_at(one.cell, net.way))], net.node});
            }
        }
    }

    // ---- the connections in one cell
    void connections(size_t d) {
        const Cell& cell = circuit_.cells[in_.definitions_[d].cell];
        const size_t first = circuit_.shared_nodes.size() + cell.ports;
        struct Use {
            std::array<std::uint8_t, kEnds> ends{}; // as Ends, up to 255
            std::uint8_t pins = 0;                  // up to 2
            std::uint16_t place = 0;                // the first pin, on `part`
            std::uint32_t part = 0;
        };
        std::vector<Use> uses(cell.nodes.size());
        std::uint32_t part = 0;
        const size_t devices = device_count(cell);
        in_.devices_.for_each_part(cell, [&](const ElementLine&, const std::vector<NodeId>& nodes, string_view kind) {
            for (size_t k = 0; k < nodes.size(); ++k) {
                if (nodes[k] < first || nodes[k] - first >= uses.size()) continue;
                Use& use = uses[nodes[k] - first];
                if (use.pins == 0) use.part = part, use.place = static_cast<std::uint16_t>(k);
                if (use.pins < 2) ++use.pins;
                Ends ends{};
                if (kind.empty()) ends = in_.ends_[cell.calls[part - devices].cell].ports[k];
                else ends[end_of(kind, k)] = 1;
                for (size_t e = 0; e < kEnds; ++e) use.ends[e] = static_cast<std::uint8_t>(std::min<Count>(255, use.ends[e] + ends[e]));
            }
            ++part;
        });

        std::vector<bool> is_port(uses.size()); // of a top cell: its ports are nodes of it
        if (cell.ports == 0) for (NodeId node : in_.port_nodes(cell)) if (node != kNoId && node >= first) is_port[node - first] = true;
        for (size_t k = 0; k < uses.size(); ++k) {
            const Use& use = uses[k];
            const auto node = static_cast<NodeId>(first + k);
            if (use.pins == 0 || is_port[k] || in_.global_of(cell, node) != Navigator::kNoGlobal || from_above_.count({d, node}) != 0) continue;
            const bool is_driven = use.ends[Drives] || use.ends[Passives] || use.ends[Unknowns];
            if (use.pins > 1 && (is_driven || !(use.ends[Gates] || use.ends[Bulks]))) continue;
            Check check;
            check.level = Warning;
            check.definition = d;
            check.net = string(cell.nodes[k]);
            if (use.pins > 1) {
                check.kind = NoDriver;
                check.title = "Nothing drives the net " + check.net;
                check.more = use.ends[Gates] ? "Only gates are connected to it." : "Only bulks are connected to it.";
                const ElementLine& line = line_at(cell, use.part, devices);
                set_line(check, line);
            } else {
                one_pin(check, cell, use.part, use.place, use.ends, devices, is_driven);
                if (check.title.empty()) continue;
            }
            add(std::move(check));
        }
        bulks(d, cell);
    }

    static const ElementLine& line_at(const Cell& cell, size_t part, size_t devices) {
        return part < devices ? *device_at(cell, part).line : *cell.calls[part - devices].line;
    }
    static void set_line(Check& check, const ElementLine& line) {
        check.file = line.file;
        check.line = line.name_span().line;
    }

    // A net with a single connection
    void one_pin(Check& check, const Cell& cell, size_t part, size_t place, const std::array<std::uint8_t, kEnds>& ends, size_t devices, bool is_driven) const {
        const ElementLine& line = line_at(cell, part, devices);
        const string name(line.name());
        check.element = name;
        set_line(check, line);
        check.more = "Its net " + check.net + " has no other connection.";
        const Call* call = part < devices ? nullptr : &cell.calls[part - devices];
        const string_view kind = call != nullptr ? in_.devices_.kind_of(*call) : in_.devices_.kind_of(device_at(cell, part));
        if (kind.empty()) {
            if (!is_driven && !ends[Gates] && !ends[Bulks]) return check.title.clear(); // (nothing inside uses the pin)
            const string pin(in_.port_name(circuit_.cells[call->cell], place));
            if (!is_driven) {
                check.kind = OpenInput;
                check.title = "The input " + pin + " of " + name + " is open";
            } else {
                check.level = Note;
                check.kind = Unused;
                const bool is_output = string_view(Navigator::direction(in_.reach_[call->cell][place])) == "out";
                check.title = (is_output ? "The output " : "The pin ") + pin + " of " + name + " is not used";
            }
            return;
        }
        const End end = end_of(kind, place);
        const bool is_bipolar = kind == "npn" || kind == "pnp" || kind == "bjt", is_mos = is_transistor(kind);
        if (end == Gates || end == Bulks) {
            check.kind = end == Gates ? OpenGate : OpenBulk;
            check.title = "The " + string(end == Gates ? (is_bipolar ? "base" : is_mos ? "gate" : "input") : is_bipolar ? "substrate" : "bulk") + " of " + name + " is open";
            return;
        }
        check.level = Note;
        check.kind = OneEnd;
        const string what = is_mos ? (place == 0 ? "drain" : "source") : is_bipolar ? (place == 0 ? "collector" : "emitter") : "";
        check.title = !what.empty() ? "The " + what + " of " + name + " is open" : (end == Unknowns ? "Pin " + std::to_string(place + 1) + " of " : "One end of ") + name + " is open";
    }

    // An NMOS with its bulk on a power supply, a PMOS with its bulk on ground. (Not one that lies
    // between two supplies with its bulk at the lower one: `MN vdd3 vdd3 vdd2 vdd2`.)
    void bulks(size_t d, const Cell& cell) {
        const size_t devices = device_count(cell);
        std::uint32_t part = 0;
        in_.devices_.for_each_part(cell, [&](const ElementLine& line, const std::vector<NodeId>& nodes, string_view kind) {
            const size_t at = part++;
            if (is_transistor(kind) && nodes.size() > kBulk && nodes[kDrain] != nodes[kBulk]) {
                const string net = in_.net_name(cell, nodes[kBulk]);
                const char rail = rail_in(net);
                if (rail == (kind == "nmos" ? 'p' : 'n') && rail_in(in_.net_name(cell, nodes[kDrain])) != rail) wrong_bulk(d, line, net, "The bulk of " + string(line.name()), string(line.name()) + (kind == "nmos" ? " is an NMOS: its bulk belongs on the ground side." : " is a PMOS: its bulk belongs on the supply side."));
            } else if (kind.empty()) {
                const Cell& callee = circuit_.cells[cell.calls[at - devices].cell];
                for (size_t k = 0; k < nodes.size(); ++k) {
                    const char type = Navigator::bulks_of(in_.reach_[cell.calls[at - devices].cell][k]);
                    if (type == 0) continue;
                    const string net = in_.net_name(cell, nodes[k]);
                    const char rail = rail_in(net), wrong = type == 'n' ? 'p' : 'n';
                    if (rail != wrong || rail_in(in_.port_name(callee, k)) == wrong) continue;
                    wrong_bulk(d, line, net, "The " + string(type == 'n' ? "NMOS" : "PMOS") + " bulks in " + string(line.name()), "They are on its pin " + string(in_.port_name(callee, k)) + ".");
                }
            }
        });
    }

    // ---- the two sides of a differential pair that are not the same, and a current mirror with two lengths or models
    void matching(size_t d) {
        for (const Match& match : in_.matches_in(circuit_.cells[in_.definitions_[d].cell])) {
            const Branch& first = match.branches.front();
            std::vector<const Branch*> longer, others;
            for (const Branch& one : match.branches) {
                const double ratio = match.is_mirror ? 1 : ratio_of(one, first);
                if (!is_as_long(one, first) || (ratio != 0 && std::abs(ratio - 1) > 1e-4)) longer.push_back(&one);
                else if (one.model != first.model) others.push_back(&one);
            }
            const string what = match.is_mirror ? "current mirror" : "differential pair";
            auto add_one = [&](const std::vector<const Branch*>& wrong, const string& title, auto text_of_one) {
                if (wrong.empty()) return;
                Check check;
                check.level = Warning;
                check.kind = Matching;
                check.definition = d;
                check.element = string(wrong.front()->lines.front()->name());
                check.title = "The " + what + " " + name_of(first) + ", " + name_of(*wrong.front()) + " " + title;
                check.more = name_of(first) + ": " + text_of_one(first) + ".";
                for (size_t k = 0; k < wrong.size() && k < 4; ++k) check.more += " " + name_of(*wrong[k]) + ": " + text_of_one(*wrong[k]) + ".";
                if (wrong.size() > 4) check.more += " And " + std::to_string(wrong.size() - 4) + " more.";
                set_line(check, *wrong.front()->lines.front());
                add(std::move(check));
            };
            add_one(longer, match.is_mirror ? "has two lengths" : "is not the same on both sides", size_text);
            add_one(others, "has two kinds of transistors", [](const Branch& one) { return one.model; });
        }
    }
    static string name_of(const Branch& one) { return string(one.lines.front()->name()); }

    // ---- a transistor of a current mirror or of a differential pair that conducts, but is not in saturation, in the simulation
    // that is open
    void saturation(Results& results, string_view path, Found& found) const {
        struct Part { const Branch* branch; size_t part; double ratio; };
        struct Group { const Match* match; std::vector<Part> parts; }; // one for each branch, then one for each tail
        struct Groups { std::vector<Match> matches; std::vector<Group> groups; };
        std::unordered_map<const Cell*, Groups> cells;
        auto groups_of = [&](const Cell& cell) -> const Groups& {
            const auto [place, is_new] = cells.try_emplace(&cell);
            Groups& all = place->second;
            if (!is_new) return all;
            all.matches = in_.matches_in(cell);
            for (const Match& match : all.matches) {
                Group group{&match, {}};
                for (const Branch& one : match.branches) group.parts.push_back({&one, results.part_of(cell, *one.lines.front()), ratio_of(one, match.branches.front())});
                for (const Branch& one : match.tails) group.parts.push_back({&one, results.part_of(cell, *one.lines.front()), 0});
                all.groups.push_back(std::move(group));
            }
            return all;
        };
        InSimulation all;
        for (Results::Number k = 0; k < results.size(); ++k) {
            const Cell* cell = results.cell_of(k);
            if (cell == nullptr || !is_within(results, k, path)) continue;
            const size_t d = place_of(cell->def);
            if (d == kNowhere) continue;
            bool has_values = false;
            for (const Group& group : groups_of(*cell).groups) {
                auto current = [&](const Part& one) { return std::abs(results.value(k, one.part, "id")); };
                // (a branch that is switched off, or a pair that has all current on one side, is not meant)
                const double first = group.match->is_mirror ? current(group.parts[0]) : std::max(current(group.parts[0]), current(group.parts[1]));
                has_values = has_values || !std::isnan(first);
                if (!(first > kLeast)) continue;
                for (size_t n = 0; n < group.parts.size(); ++n) {
                    const Part& one = group.parts[n];
                    if (!(current(one) > std::max(kLeast, 0.01 * first * (one.ratio > 0 ? one.ratio : 1)))) continue;
                    if (!group.match->is_mirror && n < 2 && !(current(group.parts[1 - n]) > 0.01 * current(one))) continue;
                    if (ascii_lower(results.region(k, one.part)).rfind("linear", 0) != 0) continue;
                    const ElementLine& line = *one.branch->lines.front();
                    Check* one_more = all.add(d, line, Saturation, 0);
                    if (one_more == nullptr) continue;
                    Check& check = *one_more;
                    check.path = results.path_of(k);
                    const std::vector<Branch>& two = group.match->branches;
                    const string of = group.match->is_mirror ? " of the current mirror " + name_of(two.front()) : (n < 2 ? " of" : ", the tail current of") + string(" the differential pair ") + name_of(two.front()) + ", " + name_of(two.back()) + (n < 2 ? "" : ",");
                    check.title = string(line.name()) + of + " is not in saturation";
                    const double vds = std::abs(results.value(k, one.part, "vds")), vdsat = std::abs(results.value(k, one.part, "vdsat"));
                    if (!std::isnan(vds) && !std::isnan(vdsat)) check.more = "Vds is " + volts_text(vds) + ", Vdsat is " + volts_text(vdsat) + ".";
                }
            }
            all.instances[d] += has_values;
        }
        all.move_to(found);
    }
    static constexpr double kLeast = 1e-9; // A; less is a leakage

    // ---- a current between the bulk of a transistor and its source or drain: the diode there conducts
    void conducting_bulks(Results& results, string_view path, Found& found) const {
        struct Part { size_t part; bool is_pmos; const ElementLine* line; };
        std::unordered_map<const Cell*, std::vector<Part>> cells;
        InSimulation all;
        for (Results::Number k = 0; k < results.size(); ++k) {
            const Cell* cell = results.cell_of(k);
            if (cell == nullptr || results.is_in_device(k) || !is_within(results, k, path)) continue;
            const size_t d = place_of(cell->def);
            if (d == kNowhere) continue;
            const auto [place, is_new] = cells.try_emplace(cell);
            std::vector<Part>& transistors = place->second;
            if (is_new) {
                size_t part = 0;
                in_.devices_.for_each_part(*cell, [&](const ElementLine& line, const std::vector<NodeId>&, string_view kind) {
                    if (kind == "nmos" || kind == "pmos") transistors.push_back({part, kind == "pmos", &line});
                    ++part;
                });
            }
            bool has_values = false;
            for (const Part& one : transistors) {
                const double sign = one.is_pmos ? -1 : 1, vbs = sign * results.value(k, one.part, "vbs"), vbd = vbs - sign * results.value(k, one.part, "vds");
                has_values = has_values || !std::isnan(vbs);
                // (forward, and more than a leakage)
                const double from_source = vbs > 0.2 ? sign * results.value(k, one.part, "ibs") : 0, from_drain = vbd > 0.2 ? sign * results.value(k, one.part, "ibd") : 0;
                const bool is_source = !(from_drain > from_source);
                const double most = is_source ? from_source : from_drain;
                if (!(most > 1e-6)) continue;
                Check* check = all.add(d, *one.line, BulkCurrent, most);
                if (check == nullptr) continue;
                const string end = is_source ? "source" : "drain", name(one.line->name());
                check->path = results.path_of(k);
                check->title = "The bulk of " + name + " conducts " + amperes_text(most);
                check->more = one.is_pmos ? "Its " + end + " is " + volts_text(is_source ? vbs : vbd) + " above its bulk, so the diode between them is on." : "Its bulk is " + volts_text(is_source ? vbs : vbd) + " above its " + end + ", so the diode between them is on.";
            }
            all.instances[d] += has_values;
        }
        all.move_to(found);
    }

    static bool is_within(const Results& results, Results::Number k, string_view level) {
        if (level.empty()) return true;
        const string path = results.path_of(k);
        return path.compare(0, level.size(), level) == 0 && (path.size() == level.size() || path[level.size()] == '.');
    }

    // What the simulation shows of one element in all instances of its cell is one row: that of the instance with the largest `size`
    struct InSimulation {
        struct Row { Check check; double size; size_t count; };
        std::map<std::pair<size_t, const ElementLine*>, Row> all;
        std::map<size_t, size_t> instances; // of each definition, those that have values

        // The row to fill in; null: it is there already
        Check* add(size_t d, const ElementLine& line, Kind kind, double size) {
            Row& one = all.try_emplace({d, &line}, Row{{}, -1, 0}).first->second;
            ++one.count;
            if (size <= one.size) return nullptr;
            one.size = size;
            one.check = {};
            one.check.level = Warning;
            one.check.kind = kind;
            one.check.definition = d;
            one.check.element = string(line.name());
            return &one.check;
        }
        void move_to(Found& to) {
            for (auto& [key, one] : all) {
                if (const size_t n = instances[key.first]; n > 1) one.check.more += (one.check.more.empty() ? "In " : " In ") + std::to_string(one.count) + " of " + std::to_string(n) + " instances.";
                set_line(one.check, *key.second);
                to.add(std::move(one.check));
            }
        }
    };
    static string volts_text(double x) {
        char text[40];
        std::snprintf(text, sizeof text, x < 0.9995 ? "%.3g mV" : "%.3g V", x < 0.9995 ? x * 1000 : x);
        return text;
    }
    static string amperes_text(double x) {
        char text[40];
        const int unit = x >= 0.9995 ? 0 : x >= 0.9995e-3 ? 1 : 2;
        static constexpr const char* kUnits[] = {"A", "mA", "\u00b5A"};
        std::snprintf(text, sizeof text, "%.3g %s", unit == 0 ? x : unit == 1 ? x * 1e3 : x * 1e6, kUnits[unit]);
        return text;
    }

    void wrong_bulk(size_t d, const ElementLine& line, const string& net, const string& what, string more) {
        Check check;
        check.level = Warning;
        check.kind = WrongBulk;
        check.definition = d;
        check.element = string(line.name());
        check.net = net;
        check.title = what + (what.back() == 's' || what.find(" bulks ") != string::npos ? " are on " : " is on ") + net;
        check.more = std::move(more);
        set_line(check, line);
        add(std::move(check));
    }

    Navigator& in_;
    const Circuit& circuit_;
    std::unordered_map<const SubcktDef*, size_t> places_; // of the definitions
    Found found_; // in the netlist itself
    std::set<string> without_model_; // whose models are not there
    std::set<const ElementLine*> without_bin_; // its size fits none
    bool has_all_files_ = true;
    std::set<std::pair<size_t, NodeId>> from_above_; // by definition
};

string Navigator::checks(string_view path) {
    if (checker_ == nullptr) { // (it takes seconds for a million devices, and the page, the lists and the agent all ask)
        if (ends_.empty()) make_ends();
        checker_ = std::make_shared<const Checker>(*this);
    }
    if (path.empty()) return !checks_.empty() ? checks_ : checks_ = checker_->answer();
    std::vector<Below> starts;
    if (!starts_at(path, starts)) return error_text("no instance has this path");
    Checker::Block block{starts.front().path, {}};
    for (const Below& one : below(starts)) {
        const auto [place, is_new] = block.cells.try_emplace(definition_of_[one.cell], one);
        if (!is_new) place->second.copies = add_counts(place->second.copies, one.copies);
    }
    return checker_->answer(&block);
}

} // namespace view
