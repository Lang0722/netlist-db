#include "netlist/complete.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <unordered_set>
#include <utility>

#include "netlist/level_walk.h"

namespace spice {

namespace {

using std::string;
using Keys = std::unordered_set<string>;

// The cells that a level defines, also in its `.if` branches
void add_cells(const Level& level, Keys& keys) {
    for_each_branch(level, [&](const Level& at) {
        for (const auto& one : at.subckt_index) keys.insert(one.first);
    });
}

class Completion {
  public:
    explicit Completion(Netlist& to) : to_(to) {
        scopes_.emplace_back();
        add_cells(to.top, scopes_[0]);
        read(to.top);
    }

    void take_from(std::vector<Netlist>& others) {
        for (; !missing_.empty(); missing_.pop_front()) {
            const string& key = missing_.front();
            for (Netlist& other : others) {
                const auto place = other.top.subckt_index.find(key);
                if (place == other.top.subckt_index.end()) continue;
                SubcktDef& def = other.top.subckts[place->second];
                add_problems(other, def);
                to_.top.subckt_index.emplace(key,
                                             static_cast<std::uint32_t>(to_.top.subckts.size()));
                to_.top.subckts.push_back(std::move(def));
                scopes_[0].insert(key);
                cell(to_.top.subckts.back());
                break;
            }
        }
        for (const Netlist& other : others) {
            add(&Level::models, &Model::name, other);
            add(&Level::params, &KeyValue::key, other);
            add(&Level::functions, &ParamFunction::name, other);
            for (const Item<Span>& net : other.top.globals) to_.top.globals.push_back(net);
        }
        link_parents(to_.top, nullptr);
    }

  private:
    // Looks for the X lines of a level whose cell is not defined there or above
    void read(const Level& level) {
        for_each_branch(level, [&](const Level& at) {
            for (const ElementLine& line : at.elements) {
                if (line.kind() != RecordKind::SubcktCall) continue;
                string key = subckt_key(line.text(line.subckt_call().subckt));
                bool is_known = false;
                for (const Keys& scope : scopes_) is_known = is_known || scope.count(key) != 0;
                if (!is_known && asked_.insert(key).second) missing_.push_back(std::move(key));
            }
            for (const SubcktDef& def : at.subckts) cell(def);
        });
    }
    void cell(const SubcktDef& def) {
        scopes_.emplace_back();
        add_cells(def.body, scopes_.back());
        read(def.body);
        scopes_.pop_back();
    }

    // The items of a list whose name is not in that list of the netlist
    template <class T>
    void add(std::vector<Item<T>> Level::*list, Span T::*name, const Netlist& other) {
        const auto key_of = [&](const Item<T>& one) { return subckt_key(one.text((*one).*name)); };
        Keys known;
        for_each_branch(to_.top, [&](const Level& at) {
            for (const Item<T>& one : at.*list) known.insert(key_of(one));
        });
        for (const Item<T>& one : other.top.*list) {
            if (known.insert(key_of(one)).second) (to_.top.*list).push_back(one);
        }
    }

    // What the parser says of the text of a definition
    void add_problems(const Netlist& other, const SubcktDef& def) {
        const Span& text = def.def->text;
        for (const NetlistDiagnostic& one : other.diagnostics) {
            const Pos& at = one.diagnostic.pos;
            if (one.file != def.file || !at.is_set() || at.start < text.start ||
                at.start >= text.start + text.len) {
                continue;
            }
            to_.diagnostics.push_back(one);
            to_.has_errors = to_.has_errors || !one.diagnostic.is_warning();
        }
    }

    Netlist& to_;
    // The cells that are defined at the top level, in the cells around the open
    // one, and in that
    std::vector<Keys> scopes_;
    std::deque<string> missing_;
    Keys asked_;
};

} // namespace

void complete(Netlist& netlist, std::vector<Netlist> others) {
    if (!others.empty()) Completion(netlist).take_from(others);
}

} // namespace spice
