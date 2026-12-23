// The values that HSPICE rejects where an instance reads them, found by
// reading and evaluating them in that instance, and the top-level `.param`
// statements, which HSPICE evaluates at the top level whether a line uses
// them or not.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "elab/card_finder.h"
#include "elab/element_values.h"
#include "models/selector.h"
#include "spice/eval.h"
#include "spice/levels.h"
#include "spice/netlist.h"

namespace spice {

struct RejectedValue {
    enum class Kind {
        // The value of an R, C or L line reads a parameter that no level of
        // its instance path defines (golden `unquoted_space`; a TC is not
        // checked: HSPICE runs `cap_name_model`, a model name after `cval`);
        // a top-level `.param` reads one that no top-level statement defines
        // (golden `pe_scope_global`, `param_undef_unused`)
        Undefined,
        // A statistical function called directly in an element value (golden
        // `stat_direct`, `stat_in_mos`)
        Statistical,
        // An X-line value that reads the name it passes, which no level
        // above the new instance defines (golden `ovr_self_global`)
        OverrideSelf,
        // An R line with a name in the value place, then a model name (golden
        // `res_name_model`)
        NameThenModel,
        // An L line whose card is an `l` card whose last `level` is not 3
        // (golden `ind_model_nolevel`, `ind_level_twice`)
        InductorLevel,
        // An M line with more than 7 nodes before its model name
        // (golden/NOTES.md, "The words before the model name of a MOSFET")
        MosfetNodes,
    };
    Kind kind = Kind::Undefined;
    // Undefined, Statistical: the value (`r`, `w`) in lower case, or the
    // top-level parameter; OverrideSelf: the name passed; NameThenModel: the
    // name in the value place
    std::string value;
    // Undefined, Statistical, OverrideSelf: the text of the value
    std::string text;
    // Undefined: the parameter not defined; Statistical: the function;
    // NameThenModel: the model; InductorLevel: the card, as written
    std::string name;
    std::size_t nodes = 0; // MosfetNodes

    // Two with the same key are one problem
    std::string key() const;
};

// The checks of the lines of instances: they keep the cards found by level.
class ValueChecks {
  public:
    // The problems of `line`, not an X line, at the end of `path`, and its model
    // when that has no card. `out` and `missing` are cleared first.
    void element(const ElementLine& line, const InstancePath& path, const Selector& selector,
                 std::vector<RejectedValue>& out, MissingCard& missing);
    // The problems of the values that the X line `line` passes to the
    // instance whose parameters are `child`. `out` is cleared first.
    static void passed(const ElementLine& line, const ParamScope& child,
                       std::vector<RejectedValue>& out);

  private:
    CardFinder cards_;
    ElementValues values_;
};

// A top-level `.param` (the last of its name) whose value reads a parameter
// that no top-level statement defines
struct UndefinedTopParam {
    const Item<KeyValue>* param = nullptr;
    RejectedValue problem; // Undefined
};

// Of the first run, in netlist order. A name that a later `.alter` run
// defines counts as defined.
std::vector<UndefinedTopParam> undefined_top_params(const Netlist& netlist, const TopLevel& top);

} // namespace spice
