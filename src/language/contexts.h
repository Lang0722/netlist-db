// The contexts in which a level of a deck is read: the instance paths that
// the engine makes for it, each with its parameters, its active `.if`
// branches and the models it sees.
//
// A level is read in the instances of its cell that the hierarchy facts give
// (at most kMaxPaths, as a hover shows them). When no instance path reaches
// the cell, or before the facts are computed, it is read where it is
// written: below its text parents, each with its defaults. A level in an
// `.if` branch that a context does not take is read as if it took it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "models/selector.h"
#include "spice/levels.h"
#include "spice/netlist.h"

namespace spice::language {

// The most instance paths of a cell that a level is read in
constexpr std::size_t kMaxPaths = 3;

// The most definitions that a search for the instance paths of a cell looks
// into: a deck of many levels with many callers at each one must not hold up
// an answer.
constexpr std::size_t kMaxSearch = 256;

// The top level of a run of a deck (the first, or the run of an `.alter`
// line with the runs before it), as the contexts below it share it
struct Run {
    TopLevel top;
    // The levels of the run, from the top level, and the active branches of
    // each
    std::vector<const Level*> levels;
    std::deque<ActiveBranches> active;
};

// Makes the run `alter` (0: the first) of `netlist`.
std::unique_ptr<Run> make_run(const Netlist& netlist, std::size_t alter);

// An X line on an instance path, and the definition it makes an instance of
struct Step {
    const ElementLine* line = nullptr;
    const SubcktDef* def = nullptr;
};

struct Context {
    // The instance path from the top level, `x1.x2` in lower case; empty at
    // the top level and where the level is read as written
    std::string instance;
    // The steps of the instance path; where the level is read as written,
    // its text parents with no X line
    std::vector<Step> steps;
    InstancePath path;
    // What the path holds
    std::unique_ptr<Run> own_run; // a run whose branches the context changed
    std::deque<ParamScope> scopes;
    std::deque<ActiveBranches> active;
    std::deque<std::vector<const Level*>> branches;

    // The parameters of the level that is read
    const ParamScope& scope() const { return *path.back().scope; }
    // The definitions of the instances on the path
    std::vector<const SubcktDef*> defs() const;
};

// How the contexts of a level were found
enum class How {
    TopLevel,  // the level is of a top level or an `.alter` run
    Instances, // the instance paths of its subckt
    Written,   // no instance path reaches its subckt: read as written
};

struct Contexts {
    How how = How::TopLevel;
    bool more = false; // the subckt has more instance paths than these
    bool with_facts = false;
    std::vector<std::unique_ptr<Context>> list;
};

// A context at the end of `run`
std::unique_ptr<Context> run_context(const Run& run);

// `context` with one more instance: of `def`, made by `line` (null: with its
// defaults)
void enter(Context& context, const SubcktDef& def, const ElementLine* line);

// `context` taking the branches `branches` (the outermost first) of the
// level at the end of its path, where it does not.
void take_branches(Context& context, const std::vector<const Level*>& branches,
                   const Netlist& netlist);

} // namespace spice::language
