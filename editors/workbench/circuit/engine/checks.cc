// What looks like a mistake, in the words of a circuit designer: what the simulator refuses, and
// what is connected in a way that it cannot work. A cell is checked once, not for each instance.
// What several cells have together is one row (a model that is missing), and what an operating point
// shows is another thing in each instance: so these are looked at for each question.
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
        read_messages();
        read_models();
        name_from_above();
        for (size_t d = 0; d < in_.definitions_.size(); ++d) if (in_.definitions_[d].is_used) pin_counts(d), connections(d), matching(d);
    }

    // A level with all that is below it. The whole netlist: then `path` is empty
    struct Block {
        string path;
        std::vector<Navigator::Below> cells;
        std::map<size_t, Navigator::Below> definitions; // of these cells: the first instance there, and all copies
    };
    string answer(const Block& block) const {
        Found here;
        messages(block, here);
        missing_cells(block, here);
        missing_models(block, here);
        if (in_.results_ != nullptr) saturation(*in_.results_, block.path, here), conducting_bulks(*in_.results_, block.path, here);
        std::array<size_t, 3> counts{}, written{};
        std::vector<const Check*> rows;
        const auto is_wanted = [&](size_t definition) { return block.path.empty() || block.definitions.count(definition) != 0; };
        for (const Found* found : {&found_, &std::as_const(here)}) {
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

    void write(JsonWriter& out, const Check& check, const char* level, const Block& block) const {
        out.begin_object();
        out.string("level", level);
        static constexpr const char* kKinds[] = {"no_file", "no_cell", "pin_count", "no_model", "size", "no_driver", "open_gate", "open_bulk", "open_input", "wrong_bulk", "bulk_current", "saturation", "matching", "text", "one_end", "unused", "models"};
        out.string("kind", kKinds[check.kind]);
        out.string("title", check.title);
        out.string("more", check.more);
        if (check.definition != kNowhere) {
            const Navigator::Below& at = block.definitions.at(check.definition);
            out.number("definition", check.definition);
            out.string("cell", in_.name_of(circuit_.cells[at.cell]));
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

    // ---- what the loader and the elaboration say
    static bool is_of_value(const string& code) { return code == "undefined_param" || code == "undefined_function" || code == "value_error"; }

    // Each message with its problem in the circuit, if it is about one
    void read_messages() {
        std::multimap<std::tuple<string, string, std::uint32_t>, const ElabProblem*> problems; // in their order: the messages have the same one
        for (const ElabProblem& p : circuit_.problems) {
            if (p.file == nullptr) continue;
            const Loc loc = in_.session_.loc(p.file, p.at.line);
            problems.emplace(std::make_tuple(string(kind_name(p.kind)), loc.file, loc.line), &p);
        }
        for (const Diag& d : in_.session_.diagnostics()) {
            if (d.code == "file_unreadable") has_all_files_ = false;
            if (d.level == DiagLevel::Info || d.code == "unresolved_subckt" || d.code == "unresolved_model" || d.code == "port_count_mismatch") continue;
            // (`C1 a b $[cap_nmos] w=5u l=3u`: a netlist for LVS has the size in place of the value)
            if (in_.session_.root_kind() == RootKind::None && d.message.find("line has no value") != string::npos) continue;
            const auto [begin, end] = problems.equal_range({d.code, d.loc.file, d.loc.line});
            const auto one = std::find_if(begin, end, [&](const auto& p) { return d.message.find(p.second->message) != string::npos; });
            messages_.emplace_back(&d, one != end ? one->second : nullptr);
            if (one != end) problems.erase(one);
        }
    }

    // The size and the values of a device of a PDK are on its X line, not in the cell that stands for it
    void to_line_of_device(const Block& block, size_t& at, const ElementLine*& line) const {
        for (size_t k = at; block.cells[k].call != nullptr; k = block.cells[k].above) {
            if (!in_.devices_.kind_of(*block.cells[k].call).empty()) at = block.cells[k].above, line = block.cells[k].call->line;
        }
    }

    // What several cells have is one message: its row leads to the first of them in the block
    void messages(const Block& block, Found& found) const {
        std::vector<size_t> numbers(circuit_.cells.size(), kNowhere); // in `block.cells`
        for (size_t k = 0; k < block.cells.size(); ++k) numbers[block.cells[k].cell] = k;
        std::unordered_set<string> encrypted; // files
        for (const auto& [message, problem] : messages_) {
            const Diag& d = *message;
            Check check;
            check.level = d.level == DiagLevel::Error ? Error : Note;
            check.more = plain(d.message);
            check.loc = d.loc;
            if (problem != nullptr && !problem->cells.empty()) {
                size_t first = kNowhere;
                const ElementLine* line = nullptr;
                for (const ElabProblem::InCell& at : problem->cells) if (numbers[at.cell] < first) first = numbers[at.cell], line = at.line;
                if (first == kNowhere) continue; // (it is somewhere else, or in a cell that nothing uses)
                if (line != nullptr && (is_of_value(d.code) || d.code == "no_bin")) to_line_of_device(block, first, line);
                check.definition = in_.definition_of_[block.cells[first].cell];
                check.path = block.cells[first].path;
                if (line != nullptr) check.element = string(line->name()), set_line(check, *line);
            } else if (problem != nullptr || !block.path.empty()) { // (of a model card; what is about no cell is a row of the whole netlist only)
                check.definition = problem != nullptr ? place_of(problem->def) : kNowhere;
                if (block.definitions.count(check.definition) == 0) continue;
            }
            const string &element = check.element, at = " in line " + std::to_string(d.loc.line);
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
            } else if (d.code == "no_bin") {
                check.kind = Size;
                check.title = "The size of " + element + " fits no model";
            } else if (d.code == "duplicate_subckt") {
                check.title = "A cell is defined twice";
            } else if (d.code == "duplicate_element") {
                check.title = "Two elements have the name " + element;
            } else if (is_of_value(d.code)) {
                check.title = element.empty() ? "A value cannot be computed" + at : "A value of " + element + " cannot be computed";
            } else if (d.code == "syntax_error") {
                check.title = "The text" + at + " cannot be read";
            } else {
                check.title = title_of(check.more, element);
                if (check.title.empty()) check.title = "A problem" + at;
            }
            found.add(std::move(check));
        }
    }

    // ---- X lines without a cell
    // One stands for a device of a PDK that is not here, or for a module of Verilog-A; or it has other pins than its cell; or that is missing
    enum class Lack { Device, Module, Pins, Cell };
    Lack lack_of(const BlackBox& box) const {
        if (in_.devices_.kind_of(box) != "instance") return Lack::Device;
        if (box.model != kNoId && circuit_.models[box.model].card != nullptr) return Lack::Module;
        return box.def != nullptr && box.def->def->ports.size() != box.nodes.size() ? Lack::Pins : Lack::Cell;
    }
    string cell_of(const BlackBox& box) const { return box.model == kNoId ? "" : string(circuit_.models[box.model].name); }
    static Check check_of(size_t d, const ElementLine& line, Kind kind) {
        Check check;
        check.kind = kind;
        check.definition = d;
        check.element = string(line.name());
        set_line(check, line);
        return check;
    }

    // What the netlist does not have, and the elements that need it: the row leads to the first one
    struct Missing {
        Check check;
        std::vector<string> users; // the first ones
        size_t count = 0;
        void add(string_view user) { if (count++ < 3) users.push_back(string(user)); }
        string text() const { return list_of(users, users.size()) + (count > users.size() ? " and " + std::to_string(count - users.size()) + " more" : "") + (count == 1 ? " uses it." : " use it."); }
    };

    void pin_counts(size_t d) {
        for (const BlackBox& box : circuit_.cells[in_.definitions_[d].cell].black_boxes) {
            if (lack_of(box) != Lack::Pins) continue;
            Check check = check_of(d, *box.line, PinCount);
            check.title = check.element + " has " + counted(box.nodes.size(), "pin", "pins") + ", its cell has " + std::to_string(box.def->def->ports.size());
            check.more = "The cell is " + cell_of(box) + ". A simulator refuses such a line, so the block is drawn without its cell.";
            add(std::move(check));
        }
    }

    void missing_cells(const Block& block, Found& found) const {
        std::map<string, Missing> cells; // by name
        for (const auto& [d, at] : block.definitions) {
            for (const BlackBox& box : circuit_.cells[at.cell].black_boxes) {
                if (lack_of(box) != Lack::Cell) continue;
                const string cell = cell_of(box);
                Missing& missing = cells[ascii_lower(cell)];
                if (missing.count == 0) {
                    missing.check = check_of(d, *box.line, NoCell);
                    if (has_encrypted_ && box.def == nullptr) missing.check.level = Warning;
                    missing.check.title = "The cell " + cell + (box.def != nullptr ? " is inside itself" : " is missing");
                }
                missing.add(box.name());
            }
        }
        for (auto& [name, missing] : cells) {
            missing.check.more = missing.text() + " The netlist does not define it" + (missing.check.level == Warning ? ", or only in its encrypted text" : "") + ", so nothing is known of its inside.";
            found.add(std::move(missing.check));
        }
    }

    // ---- device models
    template <class F>
    static void for_each_user(const Cell& cell, F use) { // of a model
        for_each_list(cell, [&](const auto& list) { for (const auto& device : list) if (device.model != kNoId && device.line->kind() != RecordKind::SubcktCall) use(device); });
    }

    void read_models() {
        // (a device whose size is not known has no card either, and its model is there: so the problems say what is missing)
        std::map<CellId, std::unordered_set<const ElementLine*>> lines; // the first one of each model that a cell misses
        for (const ElabProblem& p : circuit_.problems) if (p.kind == ElabProblem::Kind::MissingModel) for (const ElabProblem::InCell& at : p.cells) lines[at.cell].insert(at.line);
        for (const auto& [cell, some] : lines) {
            for_each_user(circuit_.cells[cell], [&wanted = some, &missing = missing_[cell]](const auto& device) { if (wanted.count(device.line) != 0) missing.insert(device.model); });
        }
        for (const Definition& one : in_.definitions_) {
            if (!one.is_used) continue;
            const Cell& cell = circuit_.cells[one.cell];
            for_each_user(cell, [&](const auto& device) { has_cards_ = has_cards_ || circuit_.models[device.model].card != nullptr; });
            for (const BlackBox& box : cell.black_boxes) if (lack_of(box) == Lack::Device) without_model_.insert(cell_of(box));
            if (const auto some = missing_.find(one.cell); some != missing_.end()) for (const ModelId id : some->second) without_model_.emplace(circuit_.models[id].name);
        }
    }

    // A netlist for LVS has none, so then it is a remark on the netlist; when others are there, it is a mistake
    void missing_models(const Block& block, Found& found) const {
        if (!has_cards_ || has_encrypted_) {
            if (without_model_.empty() || !block.path.empty()) return;
            Check check;
            check.level = Note;
            check.kind = Models;
            check.title = "The netlist does not hold the models of its devices";
            check.more = list_of({without_model_.begin(), without_model_.end()}, 4) + (!has_all_files_ ? ". They may be in the file that is missing." : has_encrypted_ ? ". They may be in its encrypted text." : ". That is usual for a netlist for LVS. Only a simulation needs them.");
            return found.add(std::move(check));
        }
        std::map<string, Missing> models; // by name
        for (const auto& [definition, at] : block.definitions) {
            const auto some = missing_.find(at.cell);
            if (some == missing_.end()) continue;
            for_each_user(circuit_.cells[at.cell], [&, d = definition](const auto& device) {
                if (some->second.count(device.model) == 0) return;
                const string name(circuit_.models[device.model].name);
                Missing& missing = models[ascii_lower(name)];
                if (missing.count == 0) {
                    missing.check = check_of(d, *device.line, NoModel);
                    missing.check.title = "The device model " + name + " is missing";
                }
                missing.add(device.name());
            });
        }
        for (auto& [name, missing] : models) {
            missing.check.more = missing.text() + " Other models are there.";
            found.add(std::move(missing.check));
        }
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
    const bool has_encrypted_ = in_.session_.netlist().has_encrypted; // (it can hold what is missing)
    std::unordered_map<const SubcktDef*, size_t> places_; // of the definitions
    Found found_; // what each cell has by itself
    std::vector<std::pair<const Diag*, const ElabProblem*>> messages_;
    std::map<CellId, std::set<ModelId>> missing_; // the models that a cell uses and that are not there
    std::set<string> without_model_;              // their names, and those of the cells that stand for a device and are not there
    bool has_cards_ = false, has_all_files_ = true;
    std::set<std::pair<size_t, NodeId>> from_above_; // by definition
};

string Navigator::checks(string_view path) {
    if (path.empty() && !checks_.empty()) return checks_; // (it takes seconds for a million devices, and the page, the lists and the agent all ask)
    std::vector<Below> starts;
    if (!starts_at(path, starts)) return error_text("no instance has this path");
    if (checker_ == nullptr) {
        if (ends_.empty()) make_ends();
        checker_ = std::make_shared<const Checker>(*this);
    }
    Checker::Block block{path.empty() ? "" : starts.front().path, below(starts, true), {}};
    if (path.empty()) {
        for (size_t d = 0; d < definitions_.size(); ++d) if (const Definition& one = definitions_[d]; one.is_used) block.definitions.emplace(d, Below{one.cell, one.path, one.copies});
        return checks_ = checker_->answer(block);
    }
    for (const Below& one : block.cells) {
        const auto [place, is_new] = block.definitions.try_emplace(definition_of_[one.cell], one);
        if (!is_new) place->second.copies = add_counts(place->second.copies, one.copies);
    }
    return checker_->answer(block);
}

} // namespace view
