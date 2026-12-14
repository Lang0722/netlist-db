// The list of every MOSFET with its model: a walk down each instance of
// the hierarchy.
#include <algorithm>
#include <unordered_map>
#include <utility>

#include "models/selector.h"
#include "spice/levels.h"
#include "spice/models.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// The definition of the subckt `name`, seen from the end of `path`: the
// nearest one. A definition in an active branch is nearer than one of its
// level.
const SubcktDef* find_subckt(const InstancePath& path, string_view name) {
    std::string key = subckt_key(name);
    auto in_level = [&](const Level& level) -> const SubcktDef* {
        auto found = level.subckt_index.find(key);
        return found == level.subckt_index.end() ? nullptr : &level.subckts[found->second];
    };
    for (std::size_t k = path.size(); k-- > 0;) {
        const std::vector<const Level*>& branches = *path[k].branches;
        for (std::size_t b = branches.size(); b-- > 0;) {
            if (const SubcktDef* def = in_level(*branches[b])) return def;
        }
        if (const SubcktDef* def = in_level(*path[k].level)) return def;
    }
    return nullptr;
}

// The parameters of an instance of `def` under `scope`, whose line passes
// `passed` (values of `file`): the `.subckt` defaults, the `.param`
// statements and the active `.if` branches (`active`) of `def`, and the
// values passed. The `m` of the line multiplies the instance, and the
// subckt does not see it.
ParamScope instance_scope(const ParamScope& scope, const SubcktDef& def, const SourceFile* file,
                          const std::vector<KeyValue>& passed, ActiveBranches& active) {
    ParamScope child = scope.child();
    // (all the instances of `def` share its definitions)
    if (!child.use_shared(&def)) {
        for (const KeyValue& kv : def.def->params) {
            child.define(text_of(def.file->text, kv.key), value_ref(*def.file, kv.value));
        }
        define_statements(child, def.body);
        child.keep_shared(&def);
    }
    auto is_multiplier = [&](const KeyValue& kv) {
        return equals_ignore_case(text_of(file->text, kv.key), "m");
    };
    for (const KeyValue& kv : passed) {
        if (!is_multiplier(kv)) child.pass(text_of(file->text, kv.key), value_ref(*file, kv.value));
    }
    activate(child, def.body, active);
    // Each value passed is computed now, so that a value passed down a
    // deep hierarchy is not a deep recursion later.
    for (const KeyValue& kv : passed) {
        if (!is_multiplier(kv)) (void)child.get(text_of(file->text, kv.key));
    }
    return child;
}

// A walk down the instance hierarchy, which calls `row` with each MOSFET
class Walk {
  public:
    Walk(const Level& top, const std::vector<const Level*>& top_active,
         const std::function<void(const MosfetRow&)>& row)
        : selector_(top, top_active), row_(row) {}

    // Goes down into an instance of `def` (`name`: of its line, or empty
    // for the level where the walk starts)
    void enter(PathLevel level, const SubcktDef* def, string_view name) {
        selector_.enter(level);
        path_.push_back(level);
        if (def != nullptr) expanding_.push_back(def);
        if (!name.empty()) prefix_.append(name).push_back('.');
    }

    // Comes back from the instance `name` of a subckt
    void leave(string_view name) {
        prefix_.resize(prefix_.size() - name.size() - 1);
        expanding_.pop_back();
        path_.pop_back();
    }

    // The rows of the level at the end of the path, whose `.if` blocks
    // give `active`
    void level(const ActiveBranches& active) {
        const Level& level = *path_.back().level;
        for (const ConditionError& e : active.errors) {
            SelectError error;
            error.kind = SelectError::Kind::Condition;
            error.name.assign(e.condition);
            error.error = e.error;
            fail("if", "", std::move(error));
        }
        if (level.blocks.empty()) {
            for (const ElementLine& line : level.elements) element(line);
        } else {
            for (const ElementLine* line :
                 in_order(level, active.branches, &Level::elements, &BlockPlace::elements)) {
                element(*line);
            }
        }
    }

  private:
    void element(const ElementLine& line) {
        if (line.kind() == RecordKind::Mosfet) {
            string_view name = line.text(line.mosfet().name);
            string_view model_name;
            SelectError error;
            if (selector_.select(line, path_, model_name, row_buffer_.selection, error)) {
                row_buffer_.path.assign(prefix_).append(name);
                row_buffer_.model_name = model_name;
                row_buffer_.ok = true;
                row_(row_buffer_);
            } else {
                fail(name, model_name, std::move(error));
            }
        } else if (line.kind() == RecordKind::SubcktCall) {
            subckt_call(line);
        }
    }

    // The rows of the instance that the X line `line` makes
    void subckt_call(const ElementLine& line) {
        const SubcktCall& x = line.subckt_call();
        string_view name = line.text(x.name);
        string_view subckt = line.text(x.subckt);
        const SubcktDef* def = find_subckt(path_, subckt);
        SelectError error;
        if (def == nullptr) {
            error.kind = SelectError::Kind::NoSubckt;
            error.name.assign(subckt);
        } else if (x.nodes.size() != def->def->ports.size()) {
            error.kind = SelectError::Kind::NodeCount;
            error.ports = def->def->ports.size();
            error.count = x.nodes.size();
        } else if (std::find(expanding_.begin(), expanding_.end(), def) != expanding_.end()) {
            error.kind = SelectError::Kind::Recursive;
        } else if (expanding_.size() >= kMaxHierarchyDepth) {
            error.kind = SelectError::Kind::TooDeep;
        } else {
            ActiveBranches active;
            ParamScope child = instance_scope(*path_.back().scope, *def, line.file, x.params, active);
            enter(PathLevel{&child, &def->body, &active.branches}, def, name);
            level(active);
            leave(name);
            return;
        }
        if (def != nullptr) error.name.assign(def->name());
        fail(name, subckt, std::move(error));
    }

    void fail(string_view name, string_view model_name, SelectError error) {
        row_buffer_.path.assign(prefix_).append(name);
        row_buffer_.model_name = model_name;
        row_buffer_.ok = false;
        row_buffer_.error = std::move(error);
        row_(row_buffer_);
    }

    Selector selector_;
    const std::function<void(const MosfetRow&)>& row_;
    InstancePath path_;
    std::string prefix_;                       // the instances above a line: `Xa.Xb.`
    std::vector<const SubcktDef*> expanding_;  // the subckts being expanded
    MosfetRow row_buffer_;
};

} // namespace

bool for_each_mosfet_model(const Netlist& netlist, std::string_view subckt,
                           const std::function<void(const MosfetRow&)>& row,
                           std::vector<FarRead>* far_reads) {
    TopLevel top = top_level(netlist);
    Walk walk(netlist.top, top.active.branches, row);
    walk.enter(PathLevel{&top.scope, &netlist.top, &top.active.branches}, nullptr, "");
    if (subckt.empty()) {
        walk.level(top.active);
    } else {
        InstancePath from_top{PathLevel{&top.scope, &netlist.top, &top.active.branches}};
        const SubcktDef* def = find_subckt(from_top, subckt);
        if (def == nullptr) return false;
        ActiveBranches active;
        ParamScope child = instance_scope(top.scope, *def, nullptr, {}, active);
        walk.enter(PathLevel{&child, &def->body, &active.branches}, def, "");
        walk.level(active);
    }
    if (far_reads != nullptr) *far_reads = top.scope.far_reads();
    return true;
}

bool model_usage(const Netlist& netlist, std::string_view subckt, ModelUsage& usage) {
    usage = ModelUsage();
    std::unordered_map<const Item<Model>*, std::size_t> model_place;
    std::unordered_map<std::string, std::size_t> error_place; // by message
    auto count = [&](const MosfetRow& row) {
        if (row.ok || row.error.is_mosfet()) usage.mosfets += 1;
        if (row.ok) {
            auto place = model_place.emplace(row.selection.model, usage.models.size());
            if (place.second) usage.models.push_back(ModelUsage::Use{row.selection.model, 0});
            usage.models[place.first->second].mosfets += 1;
        } else {
            auto place = error_place.emplace(row.error.message(), usage.errors.size());
            if (place.second) usage.errors.push_back(ModelUsage::Failure{row.error, 0, row.path});
            usage.errors[place.first->second].count += 1;
        }
    };
    if (!for_each_mosfet_model(netlist, subckt, count, &usage.far_reads)) return false;
    std::stable_sort(usage.models.begin(), usage.models.end(),
                     [](const ModelUsage::Use& a, const ModelUsage::Use& b) {
                         if (a.mosfets != b.mosfets) return a.mosfets > b.mosfets;
                         return a.model->text((*a.model)->name) < b.model->text((*b.model)->name);
                     });
    std::stable_sort(usage.errors.begin(), usage.errors.end(),
                     [](const ModelUsage::Failure& a, const ModelUsage::Failure& b) {
                         if (a.count != b.count) return a.count > b.count;
                         if (a.path != b.path) return a.path < b.path;
                         return a.error.message() < b.error.message();
                     });
    return true;
}

bool is_library(const Level& top) {
    if (!top.elements.empty()) return false;
    for (const IfBlock& block : top.blocks) {
        for (const IfBranch& branch : block.branches) {
            if (!is_library(branch.level)) return false;
        }
    }
    return true;
}

} // namespace spice
