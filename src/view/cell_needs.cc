#include "view/cell_needs.h"

#include <algorithm>
#include <deque>
#include <map>
#include <unordered_map>

#include "eval/expr.h"
#include "hier/instance.h"
#include "netlist/level_walk.h"
#include "parse/value_faults.h"
#include "text/chars.h"

namespace spice::view {

using std::size_t;
using std::string;
using std::string_view;

namespace {

// The cell that an element line can stand for. With `.option macmod` a transistor can name one in
// place of a model
string_view cell_of(const ElementLine& line) {
    switch (line.kind()) {
    case RecordKind::SubcktCall: return line.text(line.subckt_call().subckt);
    case RecordKind::Mosfet: return line.text(line.mosfet().model);
    case RecordKind::Bjt:
    case RecordKind::Jfet:
    case RecordKind::Diode: return line.text(line.model_element().model);
    default: return {};
    }
}

string inside(const string& what, string_view cell) {
    return what + ", which is defined inside the cell " + string(cell);
}

void add_calls(const Expr& expr, std::set<string>& names) {
    if (expr.kind == Expr::Kind::Call || expr.kind == Expr::Kind::Varied) names.insert(expr.name);
    for (const Expr& part : expr.parts) add_calls(part, names);
}
// The functions that an instance of this cell calls, and those that it defines, with these branches
// of its `.if` blocks
struct FunctionNames {
    std::set<string> called, own;
};
FunctionNames functions_in(const SubcktDef& def, const std::vector<const Level*>& branches) {
    FunctionNames names;
    const auto read = [&](string_view text, bool can_vary) {
        Expr tree;
        EvalError error;
        if (text.find('(') != string_view::npos && parse_expr(text, tree, error, can_vary)) {
            add_calls(tree, names.called);
        }
    };
    const auto value_in = [&](const SourceFile& file) {
        return [&](const Value& value) {
            if (value.is_expr()) read(text_of(file.text, value.text()), !value.quoted());
        };
    };
    for (const KeyValue& one : def.def->params) value_in (*def.file)(one.value);
    std::vector<const Level*> levels{&def.body};
    levels.insert(levels.end(), branches.begin(), branches.end());
    for (const Level* level : levels) {
        for (const ElementLine& line : level->elements) {
            for_each_value(*line.scope, line.record, value_in(*line.file));
        }
        for (const Item<KeyValue>& one : level->params) value_in (*one.file)(one->value);
        for (const Item<ParamFunction>& one : level->functions) {
            names.own.insert(ascii_lower(one.text(one->name))), value_in (*one.file)(one->body);
        }
        for (const Item<Model>& card : level->models) {
            for (const KeyValue& one : card->params) value_in (*card.file)(one.value);
        }
        for (const auto* voltages : {&level->initial_conditions, &level->nodesets}) {
            for (const Item<NodeVoltage>& one : *voltages) value_in (*one.file)(one->value);
        }
        for (const IfBlock& block : level->blocks) {
            for (const IfBranch& branch : block.branches) read(branch.condition, false);
        }
    }
    return names;
}

} // namespace

CellNeeds::CellNeeds(const Navigator& of) : of_(of) { add_level(of.session_.netlist().top); }

void CellNeeds::add_level(const Level& level) {
    tops_.push_back(&level);
    for (const Item<Model>& card : level.models) add_card(card.text(card->name));
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) add_level(branch.level);
    }
}

void CellNeeds::add_card(string_view model) {
    cards_.insert(ascii_lower(signal::without_bin(model)));
}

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
        for (const IfBlock& block : level.blocks) {
            for (const IfBranch& branch : block.branches) open.push_back(&branch.level);
        }
    }
}

// (A model can have a card and none for this size, and a transistor can be a cell, with `.option
// macmod`)
std::set<string> CellNeeds::missing(const std::unordered_set<string>& modules) const {
    std::set<string> names;
    const Circuit& circuit = of_.circuit_;
    const auto add = [&](std::uint32_t model) {
        if (model == kNoId || circuit.models[model].card != nullptr) return;
        const string_view name = circuit.models[model].name;
        const string key = ascii_lower(name);
        if (cards_.count(key) != 0 || modules.count(key) != 0) return;
        if (std::none_of(tops_.begin(), tops_.end(),
                         [&](const Level* level) { return level->find_subckt(name) != nullptr; })) {
            names.emplace(name);
        }
    };
    for (const Cell& cell : circuit.cells) {
        if (cell.def == nullptr ||
            (cells_.count(cell.def->def) == 0 && inner_.count(cell.def->def) == 0)) {
            continue;
        }
        for (const auto& box : cell.black_boxes) {
            if (box.def == nullptr) add(box.model);
        }
        for_each_list(cell, [&](const auto& list) {
            for (const auto& device : list) add(device.model);
        });
    }
    return names;
}

string CellNeeds::from_around(const Place& at, const InstancePath& path) const {
    std::unordered_set<const SubcktDef*> around;
    std::unordered_map<const void*, string_view> cards; // that they define: the cell of each
    std::map<string, string_view> functions; // the same, but only those that this instance takes:
                                             // which one a name is, depends on the levels above
    for (size_t k = 1; k + 1 < path.size(); ++k) {
        const string_view cell = path[k].def->name();
        around.insert(path[k].def);
        for_each_branch(path[k].def->body, [&](const Level& level) {
            for (const Item<Model>& card : level.models) cards.emplace(&card, cell);
            for (const Item<ParamFunction>& one : level.functions) {
                const string_view name = one.text(one->name);
                const Origin* used = path.back().scope->function_origin(name);
                if (used != nullptr && text_of(used->file->text, used->key).data() == name.data()) {
                    functions.emplace(ascii_lower(name), cell);
                }
            }
        });
    }
    if (around.empty()) return "";
    const Circuit& circuit = of_.circuit_;
    const std::vector<Navigator::Below> cells =
        of_.below({{of_.id_of(*at.cell), at.path, 1}}, true);
    string found;
    for (const Navigator::Below& below : cells) {
        const Cell& cell = circuit.cells[below.cell];
        for (const SubcktDef* outer = cell.def->parent; outer != nullptr; outer = outer->parent) {
            if (around.count(outer) != 0) {
                return inside("the cell " + string(cell.def->name()), cell.def->parent->name());
            }
        }
        if (!cards.empty()) {
            for_each_list(cell, [&](const auto& list) {
                for (const auto& device : list) {
                    if (device.model == kNoId || !found.empty()) continue;
                    const auto place = cards.find(circuit.models[device.model].card);
                    if (place != cards.end()) {
                        found = inside("the model " + string(signal::without_bin(
                                                          circuit.models[device.model].name)),
                                       place->second);
                    }
                }
            });
        }
        if (!found.empty()) return found;
    }
    if (functions.empty()) return "";
    std::unordered_map<CellId, FunctionNames> names;
    std::deque<LevelScope> levels; // of these cells, but for the first one
    for (size_t k = 0; k < cells.size(); ++k) {
        const SubcktDef& def = *circuit.cells[cells[k].cell].def;
        const size_t above = cells[k].above;
        if (k != 0) {
            levels.push_back(
                instance_scope(above == 0 ? *path.back().scope : levels[above - 1].scope, def,
                               cells[k].call->line));
        }
        names.emplace(cells[k].cell, functions_in(def, k == 0 ? *path.back().branches
                                                              : levels.back().active.branches));
    }
    // An instance below takes the same one, but with `parhier=local` where a level between the two
    // has its own. (So not each instance of a cell does)
    const bool can_hide = path.back().scope->parhier() == ParHier::Local;
    for (const auto& [name, outer] : functions) {
        std::vector<CellId> open{cells.front().cell};
        std::unordered_set<CellId> seen(open.begin(), open.end());
        for (size_t k = 0; k < open.size(); ++k) {
            const FunctionNames& here = names.at(open[k]);
            if (can_hide && here.own.count(name) != 0) continue;
            if (here.called.count(name) != 0) return inside("the function " + name + "()", outer);
            for (const Call& call : circuit.cells[open[k]].calls) {
                if (seen.insert(call.cell).second) open.push_back(call.cell);
            }
        }
    }
    return "";
}

} // namespace spice::view
