// A walk down the hierarchy of a netlist: from the top level or from one
// definition, every instance of a subckt under it, in netlist order. The
// walk makes the instances; a reader derives from HierarchyWalk and is told
// each level and each line.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "hier/instance.h"
#include "hier/order.h"
#include "models/selector.h"
#include "spice/levels.h"
#include "spice/models.h"
#include "spice/netlist.h"

namespace spice {

class HierarchyWalk {
  public:
    // `netlist` must outlive the walk. `point`: the values at one point of a
    // sweep, in place of those of the netlist.
    explicit HierarchyWalk(const Netlist& netlist, const SweepPoint& point = SweepPoint());
    virtual ~HierarchyWalk();
    HierarchyWalk(const HierarchyWalk&) = delete;
    HierarchyWalk& operator=(const HierarchyWalk&) = delete;

    // Walks the top level (`root` null), or one instance of `root` with its
    // default parameters. A nested definition is walked inside its text
    // parents, each an instance with its defaults, whose lines are not read.
    virtual void run(const SubcktDef* root);
    // From the subckt that a top-level X line finds by the name `subckt`
    // (empty: the top level); false when there is none.
    bool run(std::string_view subckt);
    // The subckt that a top-level X line finds by `name`; null when none.
    const SubcktDef* top_subckt(std::string_view name) const;

    // So far.
    std::vector<FarRead> far_reads() const { return top_.scope.far_reads(); }
    const std::vector<StatisticalCall>& statistical_calls() const {
        return top_.scope.statistical_calls();
    }

  protected:
    // Makes the instance of `def` at `line` (null: where the walk starts) and
    // reads it. A walk that knows what an instance holds overrides this.
    virtual void follow(const ElementLine* line, const SubcktDef& def);
    // Reads the instance `made`: its level, its lines and those below them.
    void read(const ElementLine* line, const SubcktDef& def, const LevelScope& made);

    // The begin and the end of a level, the last of `path()`: the top level,
    // the subckt where the walk starts, or the instance of an X line.
    virtual void enter();
    virtual void leave();
    // Not an X line.
    virtual void element(const ElementLine& line) = 0;
    // An X line and the definition it binds to (null when none is visible),
    // before the walk follows it or reports its problem.
    virtual void subckt_line(const ElementLine& line, const SubcktDef* def);
    // An X line that the walk cannot follow, or an `.if` condition that cannot
    // be computed (`line` null).
    virtual void problem(const ElementLine* line, SelectError error) = 0;

    // From the top level down to the one being read. The top level is first
    // also when the walk starts at a subckt, then its text parents.
    const InstancePath& path() const { return path_; }
    // The names of the X lines above the line being read, from where the
    // walk starts: `Xa.Xb.`
    const std::string& prefix() const { return prefix_; }
    const ParamScope& scope() const { return *path_.back().scope; }
    Selector& selector() { return selector_; }
    const TopLevel& top() const { return top_; }
    // The creation order that the levels of the walk follow
    const InstanceOrder& order() const { return order_; }
    // No other line is read, and an X line just met is not followed.
    void stop() { stopped_ = true; }

  private:
    void push(const LevelScope& made, const SubcktDef& def);
    void level(const ActiveBranches& active);
    void read_line(const ElementLine& line);
    const SubcktDef* followed(const ElementLine& line);
    void condition_problem(const ConditionError& failed);

    const Netlist& netlist_;
    TopLevel top_;
    InstanceOrder order_;
    Selector selector_;
    InstancePath path_;
    std::string prefix_;
    bool stopped_ = false;
};

} // namespace spice
