// A netlist together with the files that hold what it lacks.
#include "load.h"

#include <deque>
#include <filesystem>
#include <string_view>
#include <unordered_set>

#include "deck/paths.h"
#include "dspf/read.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "spice/text.h"

namespace view {

namespace {

using namespace spice;
using std::string;
using std::string_view;
using Keys = std::unordered_set<string>;

template <class F> void for_each_branch(const Level& level, F f) {
    for (const IfBlock& block : level.blocks) for (const IfBranch& branch : block.branches) f(branch.level);
}

// The cells that a level defines, also in its `.if` branches
void add_cells(const Level& level, Keys& keys) {
    for (const auto& one : level.subckt_index) keys.insert(one.first);
    for_each_branch(level, [&](const Level& branch) { add_cells(branch, keys); });
}

template <class T> void add_names(const std::vector<Item<T>> Level::* list, Span T::* name, const Level& level, Keys& keys) {
    for (const Item<T>& one : level.*list) keys.insert(subckt_key(one.text((*one).*name)));
    for_each_branch(level, [&](const Level& branch) { add_names(list, name, branch, keys); });
}

void link_parents(Level& level, const SubcktDef* parent) {
    for (SubcktDef& def : level.subckts) {
        def.parent = parent;
        link_parents(def.body, &def);
    }
    for (IfBlock& block : level.blocks) for (IfBranch& branch : block.branches) link_parents(branch.level, parent);
}

class Adder {
public:
    explicit Adder(Netlist& to) : to_(to) {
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
                to_.top.subckt_index.emplace(key, static_cast<std::uint32_t>(to_.top.subckts.size()));
                to_.top.subckts.push_back(std::move(def));
                scopes_[0].insert(key);
                cell(to_.top.subckts.back());
                break;
            }
        }
        for (Netlist& other : others) {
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
        for (const ElementLine& line : level.elements) {
            if (line.kind() != RecordKind::SubcktCall) continue;
            string key = subckt_key(line.text(line.subckt_call().subckt));
            bool is_known = false;
            for (const Keys& scope : scopes_) is_known = is_known || scope.count(key) != 0;
            if (!is_known && asked_.insert(key).second) missing_.push_back(std::move(key));
        }
        for (const SubcktDef& def : level.subckts) cell(def);
        for_each_branch(level, [&](const Level& branch) { read(branch); });
    }
    void cell(const SubcktDef& def) {
        scopes_.emplace_back();
        add_cells(def.body, scopes_.back());
        read(def.body);
        scopes_.pop_back();
    }

    template <class T> void add(std::vector<Item<T>> Level::* list, Span T::* name, const Netlist& other) {
        Keys known;
        add_names(list, name, to_.top, known);
        for (const Item<T>& one : other.top.*list) if (known.insert(subckt_key(one.text((*one).*name))).second) (to_.top.*list).push_back(one);
    }

    // What the parser says of the text of a definition
    void add_problems(const Netlist& other, const SubcktDef& def) {
        const Span& text = def.def->text;
        for (const NetlistDiagnostic& one : other.diagnostics) {
            const Pos& at = one.diagnostic.pos;
            if (one.file != def.file || !at.is_set() || at.start < text.start || at.start >= text.start + text.len) continue;
            to_.diagnostics.push_back(one);
            to_.has_errors = to_.has_errors || !one.diagnostic.is_warning();
        }
    }

    Netlist& to_;
    std::vector<Keys> scopes_; // the cells that are defined at the top level, in the open cell, and in the cells around it
    std::deque<string> missing_;
    Keys asked_;
};

// One path for a file however it is written, also for one that does not exist
string plain(const string& path) {
    std::error_code error;
    const std::filesystem::path found = std::filesystem::weakly_canonical(path, error);
    return error ? path : found.string();
}

SupplyText supply_of(const Texts& texts) {
    if (texts.empty()) return nullptr;
    Texts known = texts;
    for (auto& one : known) one.first = plain(one.first);
    return [known = std::move(known)](const string& path, SuppliedText& supplied) {
        const string file = plain(path);
        for (const auto& [name, text] : known) {
            if (name != file) continue;
            string bytes;
            if (read_file(text, bytes, supplied.error)) supplied.text = decode_text(std::move(bytes));
            return true;
        }
        return false;
    };
}

} // namespace

std::unique_ptr<query::Session> load(const std::vector<string>& files, const Texts& texts, query::LoadError& error) {
    query::LoadOptions options;
    options.path = files[0];
    options.texts = supply_of(texts);
    if (files.size() == 1) return query::Session::load(options, error);
    if (query::Session::parse(options, {}, error) == nullptr) return nullptr; // (it says why the netlist cannot be read)
    const auto parsed = std::make_shared<query::Parsed>();
    dspf::IncludedReads reads;
    ParseOptions how;
    how.supply = [&](const string& path, SuppliedText& text) { return reads.supply(path, text) || (options.texts && options.texts(path, text)); };
    parsed->deck = parse_deck(files, how);
    parsed->netlist = build_netlist(parsed->deck, 0);
    std::vector<Netlist> others;
    for (std::size_t k = 1; k < parsed->deck.top_files.size(); ++k) others.push_back(build_netlist(parsed->deck, k));
    Adder(parsed->netlist).take_from(others);
    parsed->dspf_reads = reads.take();
    return query::Session::of_parse(parsed, options, error);
}

} // namespace view
