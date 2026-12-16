// A walk down the hierarchy of a netlist: the top level, then every
// instance of a subckt under it, in netlist order. The walk makes the
// instances; a reader derives from HierarchyWalk and is told each level and
// each line.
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
    // `netlist` must outlive the walk.
    explicit HierarchyWalk(const Netlist& netlist);
    virtual ~HierarchyWalk();
    HierarchyWalk(const HierarchyWalk&) = delete;
    HierarchyWalk& operator=(const HierarchyWalk&) = delete;

    // With `subckt` not empty, walks one instance of that top-level subckt
    // with its default parameters; false when there is no such subckt.
    bool run(std::string_view subckt);

    // So far.
    std::vector<FarRead> far_reads() const { return top_.scope.far_reads(); }

  protected:
    // Whether the walk enters the instance of `def` that `line` makes; a
    // reader that knows what it holds returns false. `child` holds its
    // parameters; null when making it evaluates nothing (the line passes no
    // value and `def` has no `.if` block), and it is then made only if
    // entered.
    virtual bool follows(const ElementLine& line, const SubcktDef& def, const ParamScope* child);
    // A level, now the end of `path()`: the top level (`line` and `def`
    // null), the subckt where the walk starts (`line` null), or the
    // instance of `def` that `line` makes.
    virtual void enter(const ElementLine* line, const SubcktDef* def) = 0;
    // Not an X line.
    virtual void element(const ElementLine& line) = 0;
    // `line` is the one that `enter` got.
    virtual void leave(const ElementLine* line) = 0;
    // A line that the walk cannot follow: an X line (`word`: the subckt it
    // calls), or an `.if` condition that cannot be computed (`name` is `if`,
    // `word` empty).
    virtual void problem(std::string_view name, std::string_view word, SelectError error) = 0;

    // From the top level down to the one being read. The top level is first
    // also when the walk starts at a subckt.
    const InstancePath& path() const { return path_; }
    const ParamScope& scope() const { return *path_.back().scope; }
    Selector& selector() { return selector_; }
    const TopLevel& top() const { return top_; }
    // No other line is read.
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
    std::vector<const SubcktDef*> expanding_;
    bool stopped_ = false;
};

} // namespace spice
