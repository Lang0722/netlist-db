// The parameters of the levels of a netlist: what a level defines, which
// branch of each `.if` block is active, and the top level with `temper` and
// the `.option parhier` rule.
#pragma once

#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

#include "spice/eval.h"
#include "spice/netlist.h"

namespace spice {

// A value of `file` as the evaluator takes it; a value not set is 0.
inline ValueRef value_ref(const SourceFile& file, const Value& value) {
    if (value.is_expr()) {
        return ValueRef::of_expr(text_of(file.text, value.text()), value.fault(), value.quoted());
    }
    return ValueRef::of_number(value.is_number() ? value.as_number() : 0.0);
}

// Defines at `scope` the `.param` statements and functions of `level`, not
// those of its `.if` blocks.
void define_statements(ParamScope& scope, const Level& level);

// A condition of an `.if` or `.elseif` line that could not be computed
struct ConditionError {
    const IfBlock* block = nullptr;
    std::string_view condition;
    EvalError error;
};

// What the `.if` blocks of one level give, for one instance of it
struct ActiveBranches {
    // The active branches, in netlist order: a branch before those inside it
    std::vector<const Level*> branches;
    std::vector<ConditionError> errors;
};

// Finds the active branch of each `.if` block of `level` (its plain statements
// already defined at `scope`) and defines what the branches set. The first
// branch whose condition holds is active. A condition that cannot be computed
// leaves its block with no active branch (HSPICE stops there) and goes to
// `active.errors`.
void activate(ParamScope& scope, const Level& level, ActiveBranches& active);

// The items of one list of `level` and of its active branches (as `activate`
// gives them), in netlist order:
//     in_order(level, active.branches, &Level::options, &BlockPlace::options)
template <class T>
std::vector<const T*> in_order(const Level& level, const std::vector<const Level*>& active,
                               std::vector<T> Level::*list, std::size_t BlockPlace::*place);

// The values at one point of a sweep, in place of those of the netlist (see Loop::set)
struct SweepPoint {
    struct Parameter {
        std::string_view name;
        double value = 0;
    };
    // Of the top level. They hide its `.param` statements, but not in an `.if`
    // condition (decks `dc_param_if`, `dc_param_if_passed` of
    // scripts/hspice_kit/analyses). Of two with one name the last one counts.
    std::vector<Parameter> parameters;
    std::optional<double> temperature; // the value of `temper`
};

struct TopLevel {
    // The `.param` statements of the top level and its active branches, with
    // the last `.option parhier` (`parhier` alone means `local`). A name that
    // only a sweep or a `.data` block has is a parameter with their first value
    // (Origin::Kind::Sweep), which no condition reads. `temper` is
    // the first `.temp` value, else the last `.option tnom` number, else 25.
    ParamScope scope;
    ActiveBranches active;
    // The last number of `.option tnom`, else 25: the temperature that the
    // values of the lines are given for
    double tnom = 25;
};
TopLevel top_level(const Netlist& netlist, const SweepPoint& point = SweepPoint());

// ---------------------------------------------------------------- inline

namespace detail {

template <class T>
void add_in_order(const Level& level, const std::vector<const Level*>& active, std::size_t& next,
                  std::vector<T> Level::*list, std::size_t BlockPlace::*place,
                  std::vector<const T*>& out) {
    const std::vector<T>& items = level.*list;
    std::size_t from = 0;
    for (const IfBlock& block : level.blocks) {
        std::size_t to = block.at.*place;
        for (; from < to; ++from) out.push_back(&items[from]);
        for (const IfBranch& branch : block.branches) {
            // `active` is in the order of this walk
            if (next < active.size() && active[next] == &branch.level) {
                ++next;
                add_in_order(branch.level, active, next, list, place, out);
            }
        }
    }
    for (; from < items.size(); ++from) out.push_back(&items[from]);
}

} // namespace detail

template <class T>
std::vector<const T*> in_order(const Level& level, const std::vector<const Level*>& active,
                               std::vector<T> Level::*list, std::size_t BlockPlace::*place) {
    std::vector<const T*> out;
    std::size_t next = 0;
    detail::add_in_order(level, active, next, list, place, out);
    return out;
}

} // namespace spice
