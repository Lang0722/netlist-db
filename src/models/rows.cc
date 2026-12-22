// The list of every MOSFET with its model: a reader of the walk down the
// hierarchy.
#include <utility>

#include "hier/walk.h"
#include "models/mos_line.h"
#include "netlist/level_walk.h"
#include "spice/models.h"

namespace spice {

namespace {

using std::string_view;

// Calls `row` with each MOSFET, and with each line that the walk cannot
// follow.
class RowWalk : public HierarchyWalk {
  public:
    RowWalk(const Netlist& netlist, const std::function<void(const MosfetRow&)>& row)
        : HierarchyWalk(netlist), row_(row) {}

  protected:
    void element(const ElementLine& line) override {
        if (line.kind() != RecordKind::Mosfet) return;
        MosLine mos = selector().read(line, path());
        SelectError error;
        const bool ok = selector().select(mos, path(), row_buffer_.selection, error);
        add(line.name(), mos.model_name(), ok, std::move(error));
    }

    void problem(const ElementLine* line, SelectError error) override {
        const bool condition = line == nullptr;
        add(condition ? "if" : line->name(),
            condition ? "" : line->text(line->subckt_call().subckt), false, std::move(error));
    }

  private:
    void add(string_view name, string_view model_name, bool ok, SelectError error) {
        row_buffer_.path.assign(prefix()).append(name);
        row_buffer_.model_name = model_name;
        row_buffer_.ok = ok;
        if (!ok) row_buffer_.error = std::move(error);
        row_(row_buffer_);
    }

    const std::function<void(const MosfetRow&)>& row_;
    MosfetRow row_buffer_; // kept to reuse its memory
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

bool is_library(const Level& top) {
    bool library = true;
    for_each_branch(top, [&](const Level& level) { library = library && level.elements.empty(); });
    return library;
}

} // namespace spice
