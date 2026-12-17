// The instances in the order HSPICE creates them, for the creation-order
// rule of the function lookup (funcs.h): breadth-first, by parent, then by
// X line (golden `hier_dotted_collision*`).
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "query/old/model.h"
#include "query/old/params/budget.h"
#include "query/old/params/scope.h"

namespace spice::query::old {

struct First {
    std::string path;
    std::vector<ElemAt> lines; // that make it and its ancestors, from the root

    ElemAt line() const { return lines.back(); }
};

// The walk that last reached each node of the hierarchy graph, so a walk
// visits each node once without clearing a set.
struct Reached {
    std::uint32_t walks = 0;
    std::vector<std::uint32_t> by_node;
};

struct WalkOutcome {
    enum class Kind : std::uint8_t {
        None,     // no instance that evaluates the text
        First,    // `first` is the first one
        TooLarge, // over the budget of the call
    };
    Kind kind = Kind::None;
    First first;
};

// Whether the instance that `line` makes evaluates the text asked about
enum class Evaluates : std::uint8_t { No, Yes, OverBudget };
using EvaluatesText = std::function<Evaluates(ElemAt line, DefId def)>;

// The first instance that `evaluates` the text, breadth-first from the root,
// not through the definitions in `hidden` (sorted). Each node is visited once:
// its first instance, and those below it, come before its others. With
// `before`, the X-line indices of an instance from the root, only the
// instances created before that one.
WalkOutcome first_instance(const Database& db,
                           const std::optional<std::vector<std::uint32_t>>& before,
                           const std::vector<DefId>& hidden, const EvaluatesText& evaluates,
                           Budget& budget, Reached& reached);

} // namespace spice::query::old
