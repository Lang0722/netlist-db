#include "view/name_reader.h"

#include <algorithm>
#include <filesystem>
#include <utility>

#include "query/json_value.h"
#include "query/show.h"
#include "spice/netlist.h"
#include "text/chars.h"

namespace spice::view {

using query::Value;
using std::size_t;
using std::string;
using std::string_view;

namespace {

constexpr size_t kMostAlike = 8; // names that are told when there is none

string below(const string& path, string_view name) {
    return path.empty() ? string(name) : path + "." + string(name);
}

// What stands for a name in a text: `X1.M3` in backticks, and `v(x1.out)` of a waveform
string_view bare(string_view name) {
    name = trim(name);
    if (name.size() > 1 && name.front() == '`' && name.back() == '`') {
        name = trim(name.substr(1, name.size() - 2));
    }
    const bool is_output = name.size() > 3 && name[1] == '(' && name.back() == ')' &&
                           (ascii_lower(name[0]) == 'v' || ascii_lower(name[0]) == 'i');
    return is_output ? trim(name.substr(2, name.size() - 3)) : name;
}

string text_of(const Value& value) { return value.string() == nullptr ? "" : *value.string(); }

} // namespace

string Named::level() const { return has_level ? below(at, name) : at; }

bool name_from_root(Navigator& in, string_view path, const Named& net, string& name) {
    string level;
    if (!in.have_one_root(path, net.at, level)) return false;
    name = net.is_global ? net.name : below(level, net.name);
    return true;
}

// ---------------------------------------------------------------------- levels

bool NameReader::enter(string_view path, Level& level) {
    level = Level();
    level.is_list = path.empty() && in_.session_.root_kind() == query::RootKind::None;
    return level.is_list || in_.find_place(path, level.place);
}

NameReader::Levels NameReader::enter_all(const std::vector<string>& paths) {
    Levels levels;
    for (const string& path : paths) {
        Level level;
        if (enter(path, level)) levels.push_back(std::move(level));
    }
    return levels;
}

bool NameReader::is_file(string_view name) const {
    const string file = std::filesystem::path(in_.session_.options().path).filename().string();
    return equals_ignore_case(name, file);
}

const Definition* NameReader::cell_named(string_view name) const {
    for (const Definition& one : in_.definitions_) {
        const Cell& cell = in_.circuit_.cells[one.cell];
        if (cell.def != nullptr && equals_ignore_case(query::def_name(cell.def), name)) return &one;
    }
    return nullptr;
}

// ------------------------------------------------------------ the names in a level

void NameReader::set_call(const Level& level, const Call& call, Named& found) const {
    found = Named();
    found.what = Named::What::Element;
    found.at = level.place.path;
    found.name = call.name();
    found.kind = word_of(in_.kinds_.of(call), call.name());
    found.has_level = true;
}

void NameReader::set_device(const Level& level, const Device& device, Named& found) const {
    found = Named();
    found.what = Named::What::Element;
    found.at = level.place.path;
    found.name = device.name();
    found.kind = word_of(in_.kinds_.of(device), device.name());
    if (device.model != kNoId) {
        found.model = signal::without_bin(in_.circuit_.models[device.model].name);
    }
}

void NameReader::set_net(string path, const Cell& cell, NodeId node, Named& found) const {
    found = Named();
    found.what = Named::What::Net;
    found.at = std::move(path);
    found.name = in_.net_name(cell, node);
    found.is_global = in_.global_of(cell, node) != Navigator::kNoGlobal;
}

bool NameReader::element_in(const Level& level, string_view name, Named& found) {
    if (level.is_list) {
        for (const CellId id : in_.tops_) {
            const string cell = in_.name_of(in_.circuit_.cells[id]);
            if (!equals_ignore_case(cell, name)) continue;
            found = Named();
            found.what = Named::What::Element;
            found.name = cell;
            found.has_level = true;
            return true;
        }
        return false;
    }
    const Cell& cell = *level.place.cell;
    const CellId id = in_.id_of(cell);
    const std::uint32_t call = in_.names_.calls(id).find(
        name, [&](std::uint32_t place) { return cell.calls[place].name(); });
    if (call != NameTable::kNone) {
        set_call(level, cell.calls[call], found);
        return true;
    }
    const Device* device = in_.names_.device_in(id, name);
    if (device != nullptr) set_device(level, *device, found);
    return device != nullptr;
}

bool NameReader::is_on_net(const Cell& cell, NodeId node) const {
    bool is_on = false;
    in_.kinds_.for_each_line(
        cell, [&](const ElementLine&, const std::vector<NodeId>& nodes, const DeviceKind&) {
            is_on = is_on || std::find(nodes.begin(), nodes.end(), node) != nodes.end();
        });
    return is_on;
}

// (the ground and a net of all levels are in those where something is on them)
bool NameReader::net_in(const Level& level, string_view name, Named& found) {
    if (level.is_list) return false;
    const Cell& cell = *level.place.cell;
    NodeId node = in_.names_.node_in(in_.id_of(cell), name);
    if (node == kNoId) {
        node = in_.names_.shared_node(name);
        if (node == kNoId || !is_on_net(cell, node)) return false;
    }
    set_net(level.place.path, cell, node, found);
    return true;
}

// A net by its path from a level on, or one of all levels that only the blocks there have
bool NameReader::net_below(const Level& level, string_view name, Named& found) {
    const auto set = [&](CellId start, string path, const Net& net) {
        for (const Call* call : net.way) path = below(path, call->name());
        set_net(std::move(path), in_.cell_at(start, net.way), net.node, found);
        return true;
    };
    const Place& at = level.place;
    Net net;
    if (!level.is_list && in_.find_net(at, name, net) && net.node != kNoId) {
        return set(at.start, at.top, net);
    }
    const size_t global = in_.global_named(name);
    if (global == Navigator::kNoGlobal) return false;
    if (!level.is_list && in_.find_global(at.start, global, net)) return set(at.start, at.top, net);
    for (const CellId top : in_.tops_) { // (each of them is a circuit of its own)
        if (in_.find_global(top, global, net)) {
            return set(top, in_.name_of(in_.circuit_.cells[top]), net);
        }
    }
    return false;
}

// (a source is often called as its net, `VREF vref 0`: then the one that is spelled so is meant)
bool NameReader::in_level(const Level& level, string_view name, Named& found) {
    if (name.empty()) return false;
    const string_view asked = is_ground_name(name) ? "0" : name;
    Named element, net;
    const bool is_element = element_in(level, asked, element), is_net = net_in(level, asked, net);
    if (!is_element && !is_net) return false;
    const bool is_meant =
        is_element && (!is_net || (!wants_net_ && (element.name == name || net.name != name)));
    found = is_meant ? std::move(element) : std::move(net);
    return true;
}

// A netlister puts a letter before the name: `M7` of the schematic is `mm7`. False: none or several
// have this name
bool NameReader::without_letter(const Level& level, string_view name, Named& found) const {
    const auto is_it = [&](string_view own) {
        return own.size() > 1 && equals_ignore_case(own.substr(1), name);
    };
    size_t count = 0;
    if (level.is_list) return false;
    const Cell& cell = *level.place.cell;
    for (const Call& call : cell.calls) {
        if (is_it(call.name()) && ++count == 1) set_call(level, call, found);
    }
    for_each_list(cell, [&](const auto& list) {
        for (const Device& device : list) {
            if (is_it(device.name()) && ++count == 1) set_device(level, device, found);
        }
    });
    return count == 1;
}

bool NameReader::in_schematic(const Level& level, string_view name, Named& found) {
    return in_level(level, name, found) || without_letter(level, name, found);
}

// The end of a path of such names from this level on: `/I0/M7`, or `I0.M7`
bool NameReader::follow(Level level, string_view path, Named& found) {
    const char mark = path.find('/') != string_view::npos ? '/' : '.';
    bool is_first = true;
    while (!path.empty()) {
        const string_view name = path.substr(0, path.find(mark));
        path.remove_prefix(std::min(path.size(), name.size() + 1));
        if (name.empty()) continue;
        if (!is_first && !(found.has_level && enter(found.level(), level))) return false;
        is_first = false;
        if (!in_schematic(level, name, found)) return false;
    }
    return !is_first;
}

// ----------------------------------------------------------------- what is meant

bool NameReader::read(string_view text, const std::vector<string>& here, Named& found) {
    const string_view name = bare(text);
    found = Named();
    if (name.empty() || is_file(name)) return true;
    const Levels levels = enter_all(here);
    return as_written(name, levels, found) || as_drawn(name, levels, found);
}

// A name of the netlist
bool NameReader::as_written(string_view name, const Levels& here, Named& found) {
    for (const Level& level : here) {
        if (in_level(level, name, found)) return true;
    }
    const size_t dot = name.rfind('.');
    Level level;
    if (dot != string_view::npos && dot > 0 && dot + 1 < name.size()) {
        const string_view above = name.substr(0, dot), last = name.substr(dot + 1);
        if (enter(above, level) && in_level(level, last, found)) return true;
        for (const Level& one : here) {
            if (!one.place.path.empty() && enter(below(one.place.path, above), level) &&
                in_level(level, last, found)) {
                return true;
            }
        }
    }
    if (enter(name, level) && !level.is_list) { // (a top cell, or one that nothing uses)
        found = Named();
        found.at = level.place.path;
        found.cell = in_.name_of(*level.place.cell);
        return true;
    }
    const bool is_below = std::any_of(here.begin(), here.end(),
                                      [](const Level& one) { return !one.place.path.empty(); });
    if (is_below && enter("", level) && in_level(level, name, found)) return true;
    if (const Definition* cell = cell_named(name)) {
        found = Named();
        found.at = cell->path;
        found.cell = in_.name_of(in_.circuit_.cells[cell->cell]);
        return true;
    }
    return !here.empty() && net_below(here.front(), name, found);
}

// A name of the schematic: a path is one from the top, unless there is none. What is left can come
// from a testbench around this netlist, or from another tool: if it means one place only
bool NameReader::as_drawn(string_view name, const Levels& here, Named& found) {
    const bool is_path = name.find_first_of("./") != string_view::npos;
    Level top;
    enter("", top);
    Levels levels = here;
    levels.insert(is_path ? levels.begin() : levels.end(), top);
    for (const Level& level : levels) {
        if (in_schematic(level, name, found) || follow(level, name, found)) return true;
    }
    if (!is_path && name.find('(') == string_view::npos) return false;
    Value answer;
    const string open = here.empty() ? "" : here.front().place.path;
    query::parse_json(in_.find(name, 2, open), answer);
    if (answer["total"].natural() != 1) return false;
    const Value& one = answer["rows"][0];
    if (text_of(one["kind"]) == "cell") {
        found = Named();
        found.at = text_of(one["path"]);
        found.cell = text_of(one["cell"]);
        return true;
    }
    Level level;
    return enter(text_of(one["path"]), level) && in_level(level, text_of(one["name"]), found);
}

// ------------------------------------------------------------- what nothing has

void NameReader::add_cell(CellId cell, string_view words, Choices& choices) const {
    const string name = in_.name_of(in_.circuit_.cells[cell]);
    if (name.empty()) return; // (the top level)
    choices.cells.push_back(name);
    choices.names.push_back({choices.cells.back(), string(words) + name});
}

// All that has a name in this level, or only its nets
void NameReader::add_level(const Level& level, bool are_nets, Choices& choices) const {
    if (level.is_list) {
        for (const CellId id : in_.tops_) add_cell(id, "", choices);
        return;
    }
    const auto add = [&](string_view name) {
        choices.names.push_back({name, below(level.place.path, name)});
    };
    const Cell& cell = *level.place.cell;
    if (!are_nets) {
        for (const Call& call : cell.calls) add(call.name());
        for_each_list(cell, [&](const auto& list) {
            for (const Device& device : list) add(device.name());
        });
    }
    for (size_t k = 0; k < cell.ports; ++k) add(in_.port_name(cell, k));
    for (const auto& node : cell.nodes) add(node);
}

std::vector<string> NameReader::close_to(string_view name, const string& here, string& gap) {
    string_view path = bare(name);
    const char mark = path.find('/') != string_view::npos ? '/' : '.';
    while (!path.empty() && path.front() == mark) path.remove_prefix(1);
    gap.clear();
    Choices choices;
    Level top, level;
    if (path.empty()) return {};
    const bool has_top = enter("", top), has_here = !here.empty() && enter(here, level);
    if (path.find(mark) == string_view::npos) {
        if (has_here) add_level(level, wants_net_, choices);
        if (has_top && !top.is_list) add_level(top, wants_net_, choices);
        for (const string_view net : in_.circuit_.shared_nodes) {
            choices.names.push_back({net, string(net)});
        }
        for (const string& net : in_.comment_globals_) {
            if (!is_ground_name(net)) choices.names.push_back({net, net});
        }
        if (!wants_net_) {
            for (const Definition& one : in_.definitions_) add_cell(one.cell, "cell ", choices);
        }
        return closest_names(path, choices.names);
    }
    // (a path is one from the top, or from the level that is open)
    Named found;
    const auto part = [&] { return path.substr(0, path.find(mark)); };
    if (has_top && (!has_here || in_schematic(top, part(), found))) level = top;
    while (in_schematic(level, part(), found)) {
        if (part().size() == path.size()) return {};
        if (!found.has_level) {
            gap = below(found.at, found.name) + " is a " +
                  (found.what == Named::What::Net ? "net" : "device") + " and no level";
            return {};
        }
        if (!enter(found.level(), level)) return {};
        path.remove_prefix(part().size() + 1);
    }
    const bool is_last = part().size() == path.size();
    if (!is_last) {
        gap = level.is_list ? "there is no top cell " + string(part())
                            : (level.place.path.empty() ? "the top level" : level.place.path) +
                                  " has no " + string(part());
    }
    add_level(level, is_last && wants_net_, choices);
    return closest_names(part(), choices.names);
}

bool NameReader::find(string_view name, const string& here, Named& found, string& fault) {
    if (read(name, {here}, found)) return true;
    if (string at, own; wants_net_ && in_.find_cut_net(here, bare(name), at, own)) {
        found = Named();
        found.what = Named::What::Net;
        found.at = at;
        found.name = own;
        return true;
    }
    string gap;
    const std::vector<string> close = close_to(name, here, gap);
    std::vector<string> same, others; // in other levels, or with more letters around the name
    if (gap.empty() || close.empty()) {
        const size_t mark = name.find_last_of("./");
        const string_view last = mark == string_view::npos ? name : name.substr(mark + 1);
        Value answer;
        query::parse_json(in_.find(last.empty() ? name : last, kMostAlike, here), answer);
        for (const Value& row : answer["rows"].elements()) {
            const string own = text_of(row["name"]);
            (equals_ignore_case(own, last) ? same : others)
                .push_back(text_of(row["kind"]) == "cell" ? "cell " + own
                                                          : below(text_of(row["path"]), own));
        }
    }
    std::vector<string> alike;
    const auto add = [&](const std::vector<string>& names) {
        for (const string& one : names) {
            const bool is_new = std::find(alike.begin(), alike.end(), one) == alike.end();
            if (is_new && alike.size() < kMostAlike) alike.push_back(one);
        }
    };
    add(same), add(close), add(others);
    fault = "Nothing in the netlist is called " + string(trim(name)) +
            (gap.empty() ? "" : ": " + gap) + ".";
    for (size_t k = 0; k < alike.size(); ++k) {
        fault += (k == 0 ? " Similar names: " : ", ") + alike[k];
    }
    return false;
}

bool NameReader::read_path(string_view path, string& whole) {
    Level level;
    if (!enter(path, level)) return false;
    whole = level.place.path;
    return true;
}

bool NameReader::read_cell(string_view cell, string& path) const {
    const Definition* one = cell_named(cell);
    if (one != nullptr) path = one->path;
    return one != nullptr;
}

bool NameReader::is_element_or_cell(string_view name, const std::vector<string>& here) {
    Named found;
    for (const Level& level : enter_all(here)) {
        if (element_in(level, name, found)) return true;
    }
    return cell_named(name) != nullptr;
}

} // namespace spice::view
