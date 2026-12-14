// The list of every MOSFET with its model: a reader of the walk down the
// hierarchy.
#include <algorithm>
#include <unordered_map>
#include <utility>

#include "hier/walk.h"
#include "models/mos_line.h"
#include "spice/models.h"

namespace spice {

namespace {

using std::string_view;

// Calls `row` with each MOSFET of the walk, and with each line that the
// walk cannot follow
class RowWalk : public HierarchyWalk {
  public:
    RowWalk(const Netlist& netlist, const std::function<void(const MosfetRow&)>& row)
        : HierarchyWalk(netlist), row_(row) {}

  protected:
    void enter(const ElementLine* line, const SubcktDef*) override {
        if (line != nullptr) prefix_.append(line->text(line->subckt_call().name)).push_back('.');
    }

    void leave(const ElementLine* line) override {
        if (line == nullptr) return;
        string_view name = line->text(line->subckt_call().name);
        prefix_.resize(prefix_.size() - name.size() - 1);
    }

    void element(const ElementLine& line) override {
        if (line.kind() != RecordKind::Mosfet) return;
        string_view name = line.text(line.mosfet().name);
        MosLine mos = selector().read(line, path());
        SelectError error;
        if (selector().select(mos, path(), row_buffer_.selection, error)) {
            row_buffer_.path.assign(prefix_).append(name);
            row_buffer_.model_name = mos.model_name();
            row_buffer_.ok = true;
            row_(row_buffer_);
        } else {
            problem(name, mos.model_name(), std::move(error));
        }
    }

    void problem(string_view name, string_view word, SelectError error) override {
        row_buffer_.path.assign(prefix_).append(name);
        row_buffer_.model_name = word;
        row_buffer_.ok = false;
        row_buffer_.error = std::move(error);
        row_(row_buffer_);
    }

  private:
    const std::function<void(const MosfetRow&)>& row_;
    std::string prefix_; // the instances above a line: `Xa.Xb.`
    MosfetRow row_buffer_;
};

} // namespace

bool for_each_mosfet_model(const Netlist& netlist, std::string_view subckt,
                           const std::function<void(const MosfetRow&)>& row,
                           std::vector<FarRead>* far_reads) {
    RowWalk walk(netlist, row);
    if (!walk.run(subckt)) return false;
    if (far_reads != nullptr) *far_reads = walk.far_reads();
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
