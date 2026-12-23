// How many MOSFETs use each model: a reader of the cell walk (hier/cells.h)
// that keeps, for each cell, how many of its lines use each model or have each
// error that left a MOSFET, or a line that holds some, without a model.
#include <algorithm>
#include <map>
#include <unordered_map>
#include <utility>

#include "hier/cells.h"
#include "models/mos_line.h"
#include "spice/count.h"
#include "spice/models.h"

namespace spice {

namespace {

class UsageWalk : public CellWalk {
  public:
    explicit UsageWalk(const Netlist& netlist) : CellWalk(netlist, false) {}

    // Of the last run
    void result(ModelUsage& usage) const;

  protected:
    void enter() override { reading_.emplace_back(); }
    void element(const ElementLine& line) override;
    void problem(const ElementLine* line, SelectError error) override {
        add_error(line != nullptr ? line->name() : "if", std::move(error));
    }
    void leave() override;

  private:
    // What a MOSFET uses: a model, or the error that left it without one.
    struct Row {
        const Item<Model>* model = nullptr; // null: an error
        SelectError error;
        std::string path; // of the first line that had the error
    };
    // The lines of a level that use each row, by its index in `rows_`
    using Uses = std::map<std::size_t, Count>;

    void add_error(std::string_view name, SelectError error);

    std::vector<Row> rows_; // in the order met
    std::unordered_map<const Item<Model>*, std::size_t> by_model_;
    std::unordered_map<std::string, std::size_t> by_error_; // by message
    std::vector<Uses> reading_; // of the levels being read
    std::vector<Uses> cells_;   // by CellId
};

void UsageWalk::element(const ElementLine& line) {
    if (line.kind() != RecordKind::Mosfet) return;
    MosLine mos = selector().read(line, path());
    Selection selection;
    SelectError error;
    if (!selector().select(mos, path(), selection, error)) {
        add_error(line.name(), std::move(error));
        return;
    }
    auto known = by_model_.emplace(selection.model, rows_.size());
    if (known.second) rows_.push_back(Row{selection.model, {}, {}});
    ++reading_.back()[known.first->second];
}

// Two errors with one message are one row: two sizes that print the same are
// one line of the list.
void UsageWalk::add_error(std::string_view name, SelectError error) {
    auto known = by_error_.emplace(error.message(), rows_.size());
    if (known.second) {
        rows_.push_back(Row{nullptr, std::move(error), prefix() + std::string(name)});
    }
    ++reading_.back()[known.first->second];
}

void UsageWalk::leave() {
    Digest content;
    for (const auto& [row, count] : reading_.back()) {
        content.add(row);
        content.add(count);
    }
    if (new_cell(content)) cells_.push_back(std::move(reading_.back()));
    reading_.pop_back();
}

void UsageWalk::result(ModelUsage& usage) const {
    const std::vector<Count> copies = this->copies({root()});
    std::vector<Count> counts(rows_.size(), 0);
    for (std::size_t cell = 0; cell < cells_.size(); ++cell) {
        for (const auto& [row, count] : cells_[cell]) {
            counts[row] = add_counts(counts[row], multiply_counts(count, copies[cell]));
        }
    }
    // In the order met, which is that of the list: the stable sorts keep it
    // for two models of one name and one count.
    for (std::size_t k = 0; k < rows_.size(); ++k) {
        const Row& row = rows_[k];
        if (row.model != nullptr) {
            usage.models.push_back(ModelUsage::Use{row.model, counts[k]});
        } else {
            usage.errors.push_back(ModelUsage::Failure{row.error, counts[k], row.path});
        }
        if (row.model != nullptr || row.error.is_mosfet()) {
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
    UsageWalk walk(netlist);
    if (!walk.run(subckt)) return false;
    walk.result(usage);
    usage.far_reads = walk.far_reads();
    return true;
}

} // namespace spice
