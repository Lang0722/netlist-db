#include "cell_needs.h"

#include <algorithm>
#include <map>
#include <unordered_map>

#include "netlist/level_walk.h"
#include "text/chars.h"

namespace view {

using namespace spice;
using std::size_t;
using std::string;
using std::string_view;

namespace {

// The cell that an element line can stand for. With `.option macmod` a transistor can name one in place of a model
string_view cell_of(const ElementLine& line) {
    switch (line.kind()) {
        case RecordKind::SubcktCall: return line.text(line.subckt_call().subckt);
        case RecordKind::Mosfet: return line.text(line.mosfet().model);
        case RecordKind::Bjt: case RecordKind::Jfet: case RecordKind::Diode: return line.text(line.model_element().model);
        default: return {};
    }
}

string inside(const string& what, string_view cell) { return what + ", which is defined inside the cell " + string(cell); }

// Is this function called there? `text` in small letters
bool calls(const string& text, const string& name) {
    for (size_t at = text.find(name); at != string::npos; at = text.find(name, at + 1)) {
        const size_t next = text.find_first_not_of(" \t", at + name.size());
        const char before = at == 0 ? ' ' : text[at - 1];
        if (!is_ascii_letter(before) && !is_ascii_digit(before) && before != '_' && next != string::npos && text[next] == '(') return true;
    }
    return false;
}

} // namespace

CellNeeds::CellNeeds(const Navigator& of) : of_(of) { add_level(of.session_.netlist().top); }

void CellNeeds::add_level(const Level& level) {
    tops_.push_back(&level);
    for (const Item<Model>& card : level.models) add_card(card.text(card->name));
    for (const IfBlock& block : level.blocks) for (const IfBranch& branch : block.branches) add_level(branch.level);
}

void CellNeeds::add_card(string_view model) { cards_.insert(ascii_lower(without_bin(model))); }

void CellNeeds::add(const SubcktDef& cell) {
    std::unordered_set<string> asked;
    std::vector<const Level*> open;
    const auto use = [&](string_view name) {
        const string key = subckt_key(name);
        if (key.empty() || !asked.insert(key).second) return;
        for (const Level* level : tops_) { // (each branch of an `.if` can have one of its own)
            const SubcktDef* def = level->find_subckt_key(key);
            if (def != nullptr && cells_.insert(def->def).second) open.push_back(&def->body);
        }
    };
    for (use(cell.name()); !open.empty();) {
        const Level& level = *open.back();
        open.pop_back();
        for (const ElementLine& line : level.elements) use(cell_of(line));
        for (const Item<Model>& card : level.models) add_card(card.text(card->name));
        for (const SubcktDef& def : level.subckts) { // (in the text of this one)
            inner_.insert(def.def);
            open.push_back(&def.body);
        }
        for (const IfBlock& block : level.blocks) for (const IfBranch& branch : block.branches) open.push_back(&branch.level);
    }
}

// (A model can have a card and none for this size, and a transistor can be a cell, with `.option macmod`)
std::set<string> CellNeeds::missing(const std::unordered_set<string>& modules) const {
    std::set<string> names;
    const Circuit& circuit = of_.circuit_;
    const auto add = [&](std::uint32_t model) {
        if (model == kNoId || circuit.models[model].card != nullptr) return;
        const string_view name = circuit.models[model].name;
        const string key = ascii_lower(name);
        if (cards_.count(key) != 0 || modules.count(key) != 0) return;
        if (std::none_of(tops_.begin(), tops_.end(), [&](const Level* level) { return level->find_subckt(name) != nullptr; })) names.emplace(name);
    };
    for (const Cell& cell : circuit.cells) {
        if (cell.def == nullptr || (cells_.count(cell.def->def) == 0 && inner_.count(cell.def->def) == 0)) continue;
        for (const auto& box : cell.black_boxes) if (box.def == nullptr) add(box.model);
        for_each_list(cell, [&](const auto& list) { for (const auto& device : list) add(device.model); });
    }
    return names;
}

string CellNeeds::from_around(const Place& at, const InstancePath& path, const string& text) const {
    std::unordered_map<const void*, string_view> cards; // of each model that is defined around it, the cell
    std::map<string, string_view> functions;
    for (size_t k = 1; k + 1 < path.size(); ++k) {
        const string_view cell = path[k].def->name();
        for_each_branch(path[k].def->body, [&](const Level& level) {
            for (const Item<Model>& card : level.models) cards.emplace(&card, cell);
            for (const Item<ParamFunction>& one : level.functions) functions.emplace(ascii_lower(one.text(one->name)), cell);
        });
    }
    const Circuit& circuit = of_.circuit_;
    string found;
    for (const Navigator::Below& one : of_.below({{of_.id_of(*at.cell), at.path, 1}}, true)) {
        const Cell& cell = circuit.cells[one.cell];
        const SubcktDef* outer = cell.def;
        while (outer->parent != nullptr) outer = outer->parent;
        if (!has(*outer->def)) return inside("the cell " + string(cell.def->name()), cell.def->parent->name());
        if (!cards.empty()) for_each_list(cell, [&](const auto& list) {
            for (const auto& device : list) {
                if (device.model == kNoId || !found.empty()) continue;
                const auto place = cards.find(circuit.models[device.model].card);
                if (place != cards.end()) found = inside("the model " + string(without_bin(circuit.models[device.model].name)), place->second);
            }
        });
        if (!found.empty()) return found;
    }
    const string lower = functions.empty() ? "" : ascii_lower(text);
    for (const auto& [name, cell] : functions) if (calls(lower, name)) return inside("the function " + name + "()", cell);
    return "";
}

} // namespace view
