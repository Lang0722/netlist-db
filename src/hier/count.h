// The counting walk: a walk down the hierarchy that sums what a reader
// counts over the instances, in time that grows with the size of the
// netlist, not of the expanded hierarchy. An instance whose key (count.cc)
// was met before adds the counts kept for it, and the walk does not go in.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "hier/count/memo.h"
#include "hier/count/reads.h"
#include "hier/walk.h"

namespace spice {

class CountWalk;

// What a counting walk counts: each call adds uses with `CountWalk::count`.
// The uses at a line may depend only on what the key of an instance holds:
// the line, the definitions that the lines find for model and subckt names,
// the subckts open above, and the values of the expressions that
// count/reads.h follows (the values passed, the `.param` statements and
// defaults, the `.if` conditions, the sizes of a MOSFET and the limits of
// its bins; with `reads_values`, every value of an element line). A text a
// reader keeps of the first use met (a path) is no count.
class CountReader {
  public:
    virtual ~CountReader();
    // Whether the uses depend on the values of the element lines.
    virtual bool reads_values() const;
    // A level: where the walk starts (`line` null; `def` null for the top
    // level), or the instance of `def` that `line` makes.
    virtual void enter(const ElementLine* line, const SubcktDef* def, CountWalk& walk);
    // The end of the level that `enter` began, before its counts go to the
    // level above.
    virtual void leave(const ElementLine* line, CountWalk& walk);
    // A line that is not an X line.
    virtual void element(const ElementLine& line, CountWalk& walk);
    // An X line and the definition it binds to (null when none is visible),
    // before the walk follows it.
    virtual void subckt_line(const ElementLine& line, const SubcktDef* def, CountWalk& walk);
    // The parameters (`child`) of the instance of `def` that the X line
    // `line` makes, before the walk enters it or adds the counts kept for
    // it. Null when the line passes no value and `def` has no `.if` block.
    virtual void instance(const ElementLine& line, const SubcktDef& def, const ParamScope* child,
                          CountWalk& walk);
    // An X line that the walk cannot follow, or an `.if` condition that
    // cannot be computed (`line` null, `name` is `if`).
    virtual void problem(const ElementLine* line, std::string_view name, const SelectError& error,
                         CountWalk& walk);
};

class CountWalk : private HierarchyWalk {
  public:
    // `netlist` and `reader` must outlive the walk.
    CountWalk(const Netlist& netlist, CountReader& reader);
    ~CountWalk() override;

    // Walks from `root` (null: the top level; see HierarchyWalk::run) and
    // gives the count of each use met. The walk can run again from another
    // root: what it keeps stays valid.
    void run(const SubcktDef* root, Counts& counts);
    using HierarchyWalk::far_reads;
    using HierarchyWalk::top_subckt;

    // For the reader: one more of `use` at the level being read.
    void count(Use use) {
        Count& n = open_.back().counts[use];
        if (n != kCountOverflow) ++n;
    }
    using HierarchyWalk::path;
    using HierarchyWalk::scope;
    using HierarchyWalk::selector;
    using HierarchyWalk::top;
    // The names of the X lines above the line being read, from the root:
    // `Xa.Xb.`
    const std::string& prefix() const { return prefix_; }
    // Of the level being read; null for the top level.
    const SubcktDef* definition() const { return open_.back().def; }

  private:
    // A level that the walk is reading.
    struct Open {
        // The uses of the level and below.
        std::unordered_map<Use, Count> counts;
        Context context = kTopContext;
        ListNumber list = kTopList; // of the levels with models it sees
        const SubcktDef* def = nullptr; // null for the top level

        // For the instance that an X line makes:
        std::size_t level = 0;          // of the line: the subckts above it
        std::size_t height = 0;         // the most levels an instance of `def` held so far
        std::size_t deepest_before = 0; // `deepest_` when the walk went in
        bool kept = false;              // its counts go to the memo, under `key`
        MemoKey key;
        // InstanceOrder::asked at its X line, before its parameters: a value
        // computed with the creation order depends on where the instance is,
        // so it is not kept
        std::uint64_t asked = 0;
    };

    bool follows(const ElementLine& line, const SubcktDef& def, const ParamScope* child) override;
    void subckt_line(const ElementLine& line, const SubcktDef* def) override;
    void enter(const ElementLine* line, const SubcktDef* def) override;
    void element(const ElementLine& line) override;
    void leave(const ElementLine* line) override;
    void problem(std::string_view name, std::string_view word, SelectError error) override;
    MemoKey key_of(const ElementLine& line, const ParamScope* child, const Open& instance);

    CountReader& reader_;
    std::vector<Open> open_;   // the levels being read, the root first
    Open next_;                // the instance that `follows` let the walk enter
    Counts* counts_ = nullptr; // of the run
    std::string prefix_;
    // The X line that the walk reads, for `problem`.
    const ElementLine* subckt_line_ = nullptr;
    std::uint64_t asked_at_line_ = 0; // InstanceOrder::asked there

    Memo memo_;
    Lists lists_; // of the levels with models
    ReadFinder reads_;
    Context next_context_ = kFirstNewContext;
    // The most levels an instance of each definition holds: its own and
    // those below it (see (4) in count.cc).
    std::unordered_map<const SubcktDef*, std::size_t> heights_;
    std::size_t deepest_ = 0; // the deepest level reached below the open instance
};

} // namespace spice
