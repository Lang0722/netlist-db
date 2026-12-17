// The order in which HSPICE creates the instances, searched lazily for each
// function name and kept for the load.
#include "hier/order.h"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <set>

#include "eval/math.h"
#include "eval/scope_data.h"
#include "hier/instance.h"
#include "hier/roots.h"
#include "text/chars.h"

namespace spice {

namespace {

// The `.param` functions that `level` defines, its `.if` branches included
void add_functions(const Level& level, std::unordered_set<std::string>& names) {
    std::string name;
    std::vector<std::string> args;
    for (const Item<KeyValue>& param : level.params) {
        if (function_key(param.text(param->key), name, args)) names.insert(name);
    }
    for (const Item<ParamFunction>& function : level.functions) {
        names.insert(ascii_lower(function.text(function->name)));
    }
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) add_functions(branch.level, names);
    }
}

std::unordered_set<std::string> functions_of(const SubcktDef& def) {
    std::unordered_set<std::string> names;
    std::string name;
    std::vector<std::string> args;
    for (const KeyValue& kv : def.def->params) {
        if (function_key(text_of(def.file->text, kv.key), name, args)) names.insert(name);
    }
    add_functions(def.body, names);
    return names;
}

// The branches of every `.if` block of `level`, in the order of `in_order`
void add_branches(const Level& level, std::vector<const Level*>& out) {
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) {
            out.push_back(&branch.level);
            add_branches(branch.level, out);
        }
    }
}

bool overrides(const ElementLine& line, std::string_view name) {
    for (const KeyValue& kv : line.subckt_call().params) {
        if (equals_ignore_case(line.text(kv.key), name)) return true;
    }
    return false;
}

} // namespace

InstanceOrder::InstanceOrder(const Netlist& netlist, ParHier parhier) : netlist_(netlist) {
    add_functions(netlist.top, at_top_);
    for (const SubcktDef* def : all_definitions(netlist)) {
        for (const std::string& name : functions_of(*def)) {
            bool top = at_top_.count(name) != 0;
            bool rule = parhier == ParHier::Local ? top || is_builtin(name)
                                                  : !top && is_builtin(name);
            if (!rule) continue;
            concerned_.insert(name);
            definers_[name].insert(def);
        }
    }
}

InstanceOrder::~InstanceOrder() = default;

bool InstanceOrder::concerns(std::string_view name) const {
    return concerned_.count(std::string(name)) != 0;
}

EarlierCalls InstanceOrder::earlier(const std::vector<InstanceStep>& path, const TextUnit& unit,
                                    std::string_view name) {
    ++asked_;
    if (path.empty()) return EarlierCalls::None;
    Search& any = search("");
    Search& none = search(name);
    if (any.over || none.over) return decide(EarlierCalls::Unknown, name, {});
    std::uint32_t first_any = first(any, path, unit);
    if (first_any == kNone) return EarlierCalls::None;
    std::vector<const ElementLine*> any_lines = lines_of(any, first_any);
    const EarlierCalls before =
        created_before(any_lines, path) ? EarlierCalls::AllFound : EarlierCalls::None;
    std::uint32_t first_none = first(none, path, unit);
    if (first_none == kNone) return before;
    std::vector<const ElementLine*> none_lines = lines_of(none, first_none);
    if (!created_before(none_lines, path)) {
        // This instance finds a `.param` function unless it is `first_none`;
        // a later one that finds none takes the top-level function if any
        bool is_this = none_lines.size() == path.size();
        for (std::size_t k = 0; is_this && k < path.size(); ++k) {
            is_this = none_lines[k] == path[k].line;
        }
        if (is_this || at_top_.count(std::string(name)) != 0) return before;
        return decide(before, name, none_lines, true);
    }
    return decide(none_lines == any_lines ? EarlierCalls::FirstFoundNone
                                          : EarlierCalls::LaterFoundNone,
                  name, none_lines);
}

EarlierCalls InstanceOrder::decide(EarlierCalls earlier, std::string_view name,
                                   const std::vector<const ElementLine*>& first, bool after) {
    Decision decision;
    decision.earlier = earlier;
    decision.after = after;
    decision.name = std::string(name);
    for (const ElementLine* line : first) {
        if (!decision.first.empty()) decision.first += '.';
        decision.first += line->name();
    }
    ++decided_;
    decisions_.push_back(std::move(decision));
    if (decisions_.size() > kMaxDecisionsKept) decisions_.pop_front();
    return earlier;
}

InstanceOrder::Search& InstanceOrder::search(std::string_view name) {
    std::unique_ptr<Search>& found = searches_[std::string(name)];
    if (found == nullptr) {
        found = std::make_unique<Search>();
        auto definers = definers_.find(std::string(name));
        if (definers != definers_.end()) found->hidden = definers->second;
        run(*found);
    }
    return *found;
}

// Breadth-first from the top level. An X line makes an instance where a walk
// follows it (can_follow).
void InstanceOrder::run(Search& search) {
    if (top_ == nullptr) top_ = std::make_unique<TopLevel>(top_level(netlist_));
    constexpr std::size_t kTop = SIZE_MAX;
    // An instance that the search goes into
    struct Entered {
        std::size_t parent = kTop; // in `entered`
        std::uint32_t instance = kNone;
        const SubcktDef* def = nullptr;
        ParamScope scope;
        ActiveBranches active;
        ListNumber list = kTopList;
    };
    std::deque<Entered> entered;
    std::set<std::pair<const SubcktDef*, ListNumber>> seen;
    std::size_t lines = 0;
    std::vector<std::size_t> depth{kTop}; // the instances entered at one depth
    while (!depth.empty()) {
        std::vector<std::size_t> next;
        for (std::size_t at : depth) {
            InstancePath path;
            std::vector<const SubcktDef*> expanding;
            for (std::size_t k = at; k != kTop; k = entered[k].parent) {
                const Entered& e = entered[k];
                path.push_back(PathLevel{&e.scope, &e.def->body, &e.active.branches});
                expanding.push_back(e.def);
            }
            path.push_back(PathLevel{&top_->scope, &netlist_.top, &top_->active.branches});
            std::reverse(path.begin(), path.end());
            std::reverse(expanding.begin(), expanding.end());
            const std::uint32_t parent = at == kTop ? kNone : entered[at].instance;
            const ListNumber list = at == kTop ? kTopList : entered[at].list;

            for (const ElementLine* line : in_order(*path.back().level, *path.back().branches,
                                                    &Level::elements, &BlockPlace::elements)) {
                if (line->kind() != RecordKind::SubcktCall) continue;
                if (++lines > kMaxOrderLines) {
                    search.over = true;
                    return;
                }
                const SubcktCall& x = line->subckt_call();
                const SubcktDef* def = find_subckt(path, line->text(x.subckt));
                SelectError error;
                if (!can_follow(x, def, expanding, error) || search.hidden.count(def) != 0) {
                    continue;
                }
                const auto instance = static_cast<std::uint32_t>(search.instances.size());
                search.instances.push_back(Instance{parent, line, def});
                search.of_def[def].push_back(instance);
                search.of_line.emplace(line, instance);
                if (!seen.emplace(def, lists_.below(list, def->body)).second) continue;
                ActiveBranches active;
                ParamScope scope = instance_scope(*path.back().scope, *def, line, active);
                ListNumber below = lists_.with_branches(list, def->body, active.branches);
                next.push_back(entered.size());
                entered.push_back(
                    Entered{at, instance, def, std::move(scope), std::move(active), below});
            }
        }
        depth = std::move(next);
    }
}

// The first instance of `search` that evaluates the texts of `unit` of the
// instance at the end of `path`, or kNone
std::uint32_t InstanceOrder::first(Search& search, const std::vector<InstanceStep>& path,
                                   const TextUnit& unit) {
    const InstanceStep& at = path.back();
    if (unit.kind == TextUnit::Kind::Override) {
        auto found = search.of_line.find(at.line);
        return found == search.of_line.end() ? kNone : found->second;
    }
    auto of_def = search.of_def.find(at.def);
    if (of_def == search.of_def.end()) return kNone;
    if (unit.kind == TextUnit::Kind::Body) return of_def->second.front();
    auto& named = search.named[at.def];
    auto known = named.find(std::string(unit.name));
    if (known != named.end()) return known->second;
    std::uint32_t found = kNone;
    for (std::uint32_t instance : of_def->second) {
        if (!overrides(*search.instances[instance].line, unit.name)) {
            found = instance;
            break;
        }
    }
    named.emplace(std::string(unit.name), found);
    return found;
}

// The X lines that make `instance` and the instances above it, from the top
std::vector<const ElementLine*> InstanceOrder::lines_of(const Search& search,
                                                        std::uint32_t instance) const {
    std::vector<const ElementLine*> lines;
    for (std::uint32_t k = instance; k != kNone; k = search.instances[k].parent) {
        lines.push_back(search.instances[k].line);
    }
    std::reverse(lines.begin(), lines.end());
    return lines;
}

// By depth, then by the X lines from the top: in the first parent where they
// differ, by the order of the lines there
bool InstanceOrder::created_before(const std::vector<const ElementLine*>& a,
                                   const std::vector<InstanceStep>& b) {
    if (a.size() != b.size()) return a.size() < b.size();
    for (std::size_t k = 0; k < a.size(); ++k) {
        if (a[k] == b[k].line) continue;
        const Level& parent = k == 0 ? netlist_.top : b[k - 1].def->body;
        return rank(parent, a[k]) < rank(parent, b[k].line);
    }
    return false;
}

std::uint32_t InstanceOrder::rank(const Level& level, const ElementLine* line) {
    auto& ranks = ranks_[&level];
    if (ranks.empty()) {
        std::vector<const Level*> branches;
        add_branches(level, branches);
        std::uint32_t next = 0;
        for (const ElementLine* each :
             in_order(level, branches, &Level::elements, &BlockPlace::elements)) {
            ranks.emplace(each, next++);
        }
    }
    auto found = ranks.find(line);
    return found == ranks.end() ? kNone : found->second;
}

} // namespace spice
