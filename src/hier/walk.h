// A walk down the hierarchy of a netlist: the top level, then every
// instance of a subckt under it, in netlist order.
//
// The walk knows how an X line makes an instance (which definition it
// calls, its parameters, its active `.if` branches) and which X lines
// cannot be followed. It does not know what its lines are for: a reader
// derives from HierarchyWalk and is told each level and each line. There
// are three readers: the list of the model of each MOSFET
// (models/rows.cc), the count of the MOSFETs of each model
// (models/usage.cc) and the elaboration of the circuit (elab/).
#pragma once

#include <string_view>
#include <vector>

#include "models/selector.h"
#include "spice/levels.h"
#include "spice/models.h"
#include "spice/netlist.h"

namespace spice {

class HierarchyWalk {
  public:
    // `netlist` must live as long as the walk
    explicit HierarchyWalk(const Netlist& netlist);
    virtual ~HierarchyWalk();
    HierarchyWalk(const HierarchyWalk&) = delete;
    HierarchyWalk& operator=(const HierarchyWalk&) = delete;

    // Walks the circuit under the top level. With `subckt` not empty:
    // under one instance of that subckt (of the top level) with its
    // default parameters; false when there is no such subckt.
    bool run(std::string_view subckt);

    // The reads where HSPICE can use another value (see FarRead), so far
    std::vector<FarRead> far_reads() const { return top_.scope.far_reads(); }

  protected:
    // Whether the walk goes into the instance that the X line `line`, of
    // the level at the end of `path()`, makes of `def`. A reader that
    // knows what the instance holds without reading it returns false, and
    // the walk goes on after the line. `child` holds the parameters of the
    // instance. It is null when making the instance evaluates nothing (the
    // line passes no value and `def` has no `.if` block): the instance is
    // then made only if the walk goes into it.
    virtual bool follows(const ElementLine& line, const SubcktDef& def, const ParamScope* child);
    // The walk goes into a level, which is now the end of `path()`: the
    // top level (`line` and `def` are null), the subckt where the walk
    // starts (`line` is null), or the instance that the X line `line`
    // makes of `def`.
    virtual void enter(const ElementLine* line, const SubcktDef* def) = 0;
    // An element line of the level at the end of `path()` that is not an
    // X line
    virtual void element(const ElementLine& line) = 0;
    // Every line of the level at the end of `path()` was read, and the
    // walk leaves it. `line` is the one that `enter` got.
    virtual void leave(const ElementLine* line) = 0;
    // A line that the walk cannot follow. An X line: `name` is its name,
    // `word` the subckt that it calls. An `.if` block whose condition
    // cannot be computed: `name` is `if`, and `word` is empty.
    virtual void problem(std::string_view name, std::string_view word, SelectError error) = 0;

    // The levels from the top level down to the one being read. When the
    // walk starts at a subckt, the top level is still the first one: its
    // models and parameters are seen from below.
    const InstancePath& path() const { return path_; }
    // The parameters of the level being read
    const ParamScope& scope() const { return *path_.back().scope; }
    Selector& selector() { return selector_; }
    const TopLevel& top() const { return top_; }
    // Ends the walk: no other line is read
    void stop() { stopped_ = true; }

  private:
    void instance(const ElementLine* line, const SubcktDef& def, ParamScope& scope,
                  ActiveBranches& active);
    void level(const ActiveBranches& active);
    void subckt_call(const ElementLine& line);

    const Netlist& netlist_;
    TopLevel top_;
    Selector selector_;
    InstancePath path_;
    std::vector<const SubcktDef*> expanding_; // the subckts being expanded
    bool stopped_ = false;
};

} // namespace spice
