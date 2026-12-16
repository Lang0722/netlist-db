// The parameters of the levels of a netlist: what a level defines, which
// branch of each `.if` block is active, and the top level with `temper`
// and the `.option parhier` rule.
//
//     spice::Netlist netlist = spice::build_netlist(deck);
//     spice::TopLevel top = spice::top_level(netlist);
//     spice::EvalResult w = top.scope.get("w");
#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

#include "spice/eval.h"
#include "spice/netlist.h"

namespace spice {

// `value`, a value of `file`, as the evaluator takes it. A value that is
// not set is the number 0.
ValueRef value_ref(const SourceFile& file, const Value& value);

// Defines at `scope` the `.param` statements and the functions of `level`
// (not those of its `.if` blocks), from the places `first_param` and
// `first_function` of its lists on.
void define_statements(ParamScope& scope, const Level& level, std::size_t first_param = 0,
                       std::size_t first_function = 0);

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

// Finds the active branch of each `.if` block of `level`, whose plain
// statements `scope` has defined already, and defines what the branches
// set. The first branch whose condition holds is active. A condition that
// cannot be computed leaves its block with no active branch (HSPICE stops
// there): `active.errors` holds it.
void activate(ParamScope& scope, const Level& level, ActiveBranches& active);

// The items of one list of `level` and of its active branches `active`
// (as `activate` gives them), in netlist order. `list` chooses the list,
// and `place` the place of a block in it:
//
//     in_order(level, active.branches, &Level::options, &BlockPlace::options)
template <class T>
std::vector<const T*> in_order(const Level& level, const std::vector<const Level*>& active,
                               std::vector<T> Level::*list, std::size_t BlockPlace::*place);

// The parameters of the top level of a netlist
struct TopLevel {
    // The `.param` statements of the top level and of the active branches
    // of its `.if` blocks, with the `.option parhier` rule (the last one;
    // `parhier` alone means `local`). `temper` is the first `.temp` value,
    // else the last `.option tnom` number, else 25.
    ParamScope scope;
    ActiveBranches active;
};
TopLevel top_level(const Netlist& netlist);

// The first value of the text after a `.temp`: `75`, `=75`, `'50+25'`, `t`.
// A comma also ends a value (`50,75`), and a `$` right after a number
// starts a comment (`50$room`).
std::string_view first_temp(std::string_view raw);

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
            // (`active` is in the order of this walk)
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
