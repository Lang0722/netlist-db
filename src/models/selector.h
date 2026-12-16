// The choice of a model for one MOSFET, with what it computes kept for the
// next ones: the models of each level by name, and the ranges of the bins
// of the top level.
//
// Known gap. HSPICE evaluates the limits of each bin differently for one
// MOSFET: the first one it makes (breadth first) that looks at the bin
// evaluates them in its own instance, not where the model is defined (decks
// `q_limits_*` of `scripts/hspice_kit`, and case 7 of
// `scripts/parhier_probe.sp`). This changes the choice only if a level
// below the model binds a name that the limits read, so for at most one
// MOSFET per bin, and for none if the limits are numbers. It is not done
// here: a model is chosen from the line and the levels above it, in any
// order of the walk.
//
// Other known limits (`golden/NOTES.md`, "Comparison rounds with HSPICE as
// the reference", has the decks): HSPICE takes the fourth word as the model
// when another active line uses that word as a model, and this code looks
// at the definitions only; after the first use of a FinFET bin, HSPICE
// multiplies its `nfin` limits by `.option scalm`, and this code uses the
// limits as written.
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
#include "spice/eval.h"
#include "spice/models.h"
#include "spice/netlist.h"

namespace spice {

// A bin `name.N` of a binned model
struct Bin {
    const Item<Model>* model = nullptr;
    // Whether it sets the limits of its level (see `bin_across`)
    bool complete = false;
    // Its ranges when it is a bin of the top level, once computed: the
    // parameters of the top level are the same for every MOSFET.
    bool known = false;
    Limits limits;
    std::unique_ptr<SelectError> error; // why the ranges cannot be computed
};

// The MOSFET models of one level, by name in lower case
struct ModelIndex {
    // The model of each name without a dot (the last one, if a name is
    // defined twice)
    std::unordered_map<std::string, const Item<Model>*> exact;
    // The bins `name.suffix` of each `name`, in netlist order. A bin has a
    // name and a suffix, and no other `.`: `a.b.1` is a bin of nothing.
    std::unordered_map<std::string, std::vector<Bin>> bins;

    explicit ModelIndex(const std::vector<const Item<Model>*>& models);
    // Whether a model or bins of the name `key` are here
    bool names(const std::string& key) const {
        return exact.count(key) != 0 || bins.count(key) != 0;
    }
};

// One level of an instance path: the top level, or an instance of a subckt
struct PathLevel {
    const ParamScope* scope = nullptr;                  // its parameters
    const Level* level = nullptr;                       // its definition
    const std::vector<const Level*>* branches = nullptr; // its active `.if` branches
    // Its MOSFET models, with those of the branches (set by Selector::enter)
    ModelIndex* models = nullptr;
};
// The top level first
using InstancePath = std::vector<PathLevel>;

class Selector {
  public:
    // For a netlist whose top level `top` has the active branches `active`
    Selector(const Level& top, const std::vector<const Level*>& active);

    // The models of the definition `level`, without those of its `.if`
    // blocks
    ModelIndex& index(const Level& level);

    // Looks up the models of `level`. To be called once for each level of
    // a path, before `select` gets the path: a lookup for each instance,
    // not for each MOSFET.
    void enter(PathLevel& level) { level.models = &level_index(level); }

    // How HSPICE reads the MOSFET line `line`, at the end of the instance
    // path `path`: which of its words is the model name. (`line` and
    // `path` must live as long as the result.)
    MosLine read(const ElementLine& line, const InstancePath& path) const;

    // The model of the MOSFET `mos`, a line at the end of the instance
    // path `path`. False with `error` when no model can be chosen.
    bool select(const MosLine& mos, const InstancePath& path, Selection& out, SelectError& error);

  private:
    bool choose(std::string_view name, const Size& size, const InstancePath& path,
                Selection& out, SelectError& error);
    ModelIndex& level_index(const PathLevel& level);
    bool bin_limits(Bin& bin, const ParamScope& scope, bool at_top, Limits& out,
                    SelectError& error) const;

    ModelOptions options_;
    // The models of a definition, and those of a definition with active
    // branches (by the definition and the branches)
    std::unordered_map<const Level*, std::unique_ptr<ModelIndex>> index_;
    std::map<std::vector<const Level*>, std::unique_ptr<ModelIndex>> merged_;
};

} // namespace spice
