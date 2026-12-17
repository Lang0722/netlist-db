// How many MOSFETs use each model: a reader of the counting walk
// (hier/count.h) whose uses are the models and the errors that left a
// MOSFET, or a line that holds some, without a model.
#include <algorithm>
#include <unordered_map>
#include <utility>

#include "hier/count.h"
#include "models/mos_line.h"
#include "spice/models.h"

namespace spice {

namespace {

using std::string_view;

class ModelReader : public CountReader {
  public:
    void element(const ElementLine& line, CountWalk& walk) override;
    void problem(const ElementLine* line, string_view name, const SelectError& error,
                 CountWalk& walk) override;

    // With the counts of a run.
    void result(const Counts& counts, ModelUsage& usage) const;

  private:
    // What a MOSFET uses: a model, or the error that left it without one.
    struct Row {
        const Item<Model>* model = nullptr; // null: an error
        SelectError error;
        std::string path; // of the first line that had the error
    };

    Use error_use(const SelectError& error, string_view name, const CountWalk& walk);

    std::vector<Row> rows_; // by use: in the order met
    std::unordered_map<const Item<Model>*, Use> model_uses_;
    std::unordered_map<std::string, Use> error_uses_; // by message
};

void ModelReader::element(const ElementLine& line, CountWalk& walk) {
    if (line.kind() != RecordKind::Mosfet) return;
    MosLine mos = walk.selector().read(line, walk.path());
    Selection selection;
    SelectError error;
    if (!walk.selector().select(mos, walk.path(), selection, error)) {
        walk.count(error_use(error, line.text(line.mosfet().name), walk));
        return;
    }
    auto known = model_uses_.emplace(selection.model, static_cast<Use>(rows_.size()));
    if (known.second) rows_.push_back(Row{selection.model, {}, {}});
    walk.count(known.first->second);
}

void ModelReader::problem(const ElementLine*, string_view name, const SelectError& error,
                          CountWalk& walk) {
    walk.count(error_use(error, name, walk));
}

// Two errors with one message are one use: two sizes that print the same
// are one row of the list.
Use ModelReader::error_use(const SelectError& error, string_view name,
                                  const CountWalk& walk) {
    auto known = error_uses_.emplace(error.message(), static_cast<Use>(rows_.size()));
    if (known.second) rows_.push_back(Row{nullptr, error, walk.prefix() + std::string(name)});
    return known.first->second;
}

void ModelReader::result(const Counts& totals, ModelUsage& usage) const {
    std::vector<Count> counts(rows_.size(), 0);
    for (const auto& use : totals) counts[use.first] = use.second;
    // In the order met, which is that of the list: the stable sorts keep it
    // for two models of one name and one count.
    for (std::size_t k = 0; k < rows_.size(); ++k) {
        const Row& use = rows_[k];
        if (use.model != nullptr) {
            usage.models.push_back(ModelUsage::Use{use.model, counts[k]});
        } else {
            usage.errors.push_back(ModelUsage::Failure{use.error, counts[k], use.path});
        }
        if (use.model != nullptr || use.error.is_mosfet()) {
            usage.mosfets = add_counts(usage.mosfets, counts[k]);
        }
    }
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
}

} // namespace

bool model_usage(const Netlist& netlist, std::string_view subckt, ModelUsage& usage) {
    usage = ModelUsage();
    ModelReader reader;
    CountWalk walk(netlist, reader);
    const SubcktDef* root = nullptr;
    if (!subckt.empty()) {
        root = walk.top_subckt(subckt);
        if (root == nullptr) return false;
    }
    Counts counts;
    walk.run(root, counts);
    reader.result(counts, usage);
    usage.far_reads = walk.far_reads();
    return true;
}

} // namespace spice
