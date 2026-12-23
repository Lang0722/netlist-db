// The choice of a model for one MOSFET, keeping for the next ones the models
// of each level by name and the ranges of the bins of the top level.
//
// Known gaps (golden/NOTES.md, "Comparison rounds with HSPICE as the
// reference", has the decks). HSPICE evaluates the limits of a bin in the
// instance of the first MOSFET (breadth first) that looks at it (decks
// `q_limits_*` of `scripts/hspice_kit`, case 7 of `scripts/parhier_probe.sp`);
// here they are evaluated where the model is defined, so a model depends
// only on the line and the levels above it, in any walk order. This differs
// for at most one MOSFET per bin, and only when a level below the model
// binds a name that the limits read. HSPICE also takes the fourth word as
// the model when another active line uses it as one, and multiplies the
// `nfin` limits of a used FinFET bin by `.option scalm`; this code does not.
#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "models/bin_rules.h"
#include "models/mos_line.h"
#include "models/options.h"
#include "models/selection.h"
#include "spice/eval.h"
#include "spice/netlist.h"

namespace spice {

// A range of a bin that the choice of a model compared
struct BinRange {
    std::string_view name; // `l`, `w`, `nfin` or `wsheet`
    // The MOSFET's: L, W (W/NF when the bins compare one finger), NFIN or
    // WSHEET, after `.option scale`
    double value = 0;
    // The bin's, after `.option scalm` (but for `nfin`)
    double min = 0;
    double max = 0;
};

// A bin `name.N` of a binned model.
struct Bin {
    const Item<Model>* model = nullptr;
    bool complete = false; // it sets the limits of its level (`bin_ranges`)
    // A bin of the top level keeps its ranges once computed: the top-level
    // parameters are the same for every MOSFET.
    bool known = false;
    Limits limits;
    std::unique_ptr<SelectError> error; // why the ranges cannot be computed
};

// The MOSFET models of one level, by name in lower case.
struct ModelIndex {
    // The names without a dot; of a name defined twice, the last.
    std::unordered_map<std::string, const Item<Model>*> exact;
    // The bins `name.suffix` of each `name`, in netlist order (`bin_base`).
    std::unordered_map<std::string, std::vector<Bin>> bins;

    explicit ModelIndex(const std::vector<const Item<Model>*>& models);
    bool names(const std::string& key) const {
        return exact.count(key) != 0 || bins.count(key) != 0;
    }
};

// The top level, or an instance of a subckt.
struct PathLevel {
    const ParamScope* scope = nullptr;
    const Level* level = nullptr;                        // its lines and definitions
    const std::vector<const Level*>* branches = nullptr; // its active `.if` branches
    const SubcktDef* def = nullptr; // null: a top level
    // With those of the branches; set by Selector::enter.
    ModelIndex* models = nullptr;
};
// The top level first.
using InstancePath = std::vector<PathLevel>;

class Selector {
  public:
    Selector(const Level& top, const std::vector<const Level*>& active);

    const ModelOptions& options() const { return options_; }

    // Without the models of its `.if` blocks.
    ModelIndex& index(const Level& level);

    // Once for each level of a path, before `select` gets the path: one
    // lookup per instance, not per MOSFET.
    void enter(PathLevel& level) { level.models = &level_index(level); }

    // `line` and `path` must outlive the result.
    MosLine read(const ElementLine& line, const InstancePath& path) const;

    // Whether a level of `path` has a card or bins of the name `key` (in lower case)
    static bool names_model(const InstancePath& path, const std::string& key);

    // For a line at the end of `path`. False with `error` when no model can
    // be chosen.
    bool select(const MosLine& mos, const InstancePath& path, Selection& out, SelectError& error);

    // The ranges of the bin that `select` chose for `mos` at the end of
    // `path` (`selection`), as it compared them; none when the model is not
    // a bin. Computed again, so that a choice does not keep them.
    std::vector<BinRange> ranges(const MosLine& mos, const InstancePath& path,
                                 const Selection& selection) const;

  private:
    bool choose(std::string_view name, const Size& size, const InstancePath& path,
                Selection& out, SelectError& error);
    ModelIndex& level_index(const PathLevel& level);
    bool bin_limits(Bin& bin, const ParamScope& scope, bool at_top, Limits& out,
                    SelectError& error) const;

    ModelOptions options_;
    // By definition; and by a definition followed by its active branches.
    std::unordered_map<const Level*, std::unique_ptr<ModelIndex>> index_;
    std::map<std::vector<const Level*>, std::unique_ptr<ModelIndex>> merged_;
};

} // namespace spice
