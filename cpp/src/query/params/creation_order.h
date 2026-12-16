// The instances of the hierarchy in the order HSPICE creates them, for
// the creation-order rule of the function lookup (funcs.h).
//
// HSPICE creates the instances breadth-first: level by level, in a level
// by the order of the parents, in a parent by the order of the X lines
// (golden `hier_dotted_collision*`). So an instance comes first when it is
// less deep, or as deep with a smaller list of X-line indices.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "query/model.h"
#include "query/params/budget.h"
#include "query/params/scope.h"

namespace spice::query {

// An instance that a creation-order walk found
struct First {
    std::string path; // its instance path
    // The X lines that make it and its ancestors, from the root
    std::vector<ElemAt> lines;

    // The X line that makes the instance
    ElemAt line() const { return lines.back(); }
};

// The number of walks in one call, and the walk that last reached each
// node of the hierarchy graph (built at the first walk), so that a walk
// visits each node once without clearing a set.
struct Reached {
    std::uint32_t walks = 0;
    std::vector<std::uint32_t> by_node;
};

// How far a walk goes
struct Until {
    // Only the instances created before the instance that the X-line
    // indices `before` make from the root, when `has_before`; else to the
    // end of the hierarchy
    bool has_before = false;
    std::vector<std::uint32_t> before;
};

// What a walk found
struct WalkOutcome {
    enum class Kind : std::uint8_t {
        None,     // no instance that evaluates the text
        First,    // `first` is the first one
        TooLarge, // the walk read more X lines than the budget of the call allows
    };
    Kind kind = Kind::None;
    First first;
};

// Whether the instance that the X line `line` makes, of the definition
// `def`, evaluates the text that a walk asks about
enum class Evaluates : std::uint8_t { No, Yes, OverBudget };
using EvaluatesText = std::function<Evaluates(ElemAt line, DefId def)>;

// A breadth-first walk of the hierarchy graph from the root, through the
// nodes whose definitions are not in `hidden` (the sorted definitions of
// the function), each node once (the first instance of a node comes
// before the other ones, and so do the instances below it), as far as
// `until` says: the first instance that `evaluates` the text. Each X line
// that it reads counts against the budget of the call.
WalkOutcome first_instance(const Database& db, const Until& until,
                           const std::vector<DefId>& hidden, const EvaluatesText& evaluates,
                           Budget& budget, Reached& reached);

} // namespace spice::query
