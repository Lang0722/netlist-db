// The walk that reads each different instance of a subckt once.
//
// A cell is a definition with one set of contents: two instances of a
// definition are one cell when a reader finds the same in them (the values of
// their lines, their models, the cells below them), also when they get there
// from different parameters. A chip of 10^8 transistors has some hundred
// cells, so what a reader keeps for each cell stands for all the instances.
//
//     .subckt inv a y w=1u        X1 passes the default, so X1 and X2 are one
//     ...                         cell and X3 is another: with the top level,
//     X1 a b inv w=1u             three cells for four instances
//     X2 b c inv
//     X3 c d inv w=2u
//
// The cells are numbered from 0 as the walk leaves them (CellId): a cell comes
// after the cells of its instances.
#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "hier/lists.h"
#include "hier/reads.h"
#include "hier/reentrant.h"
#include "hier/walk.h"
#include "spice/circuit.h"
#include "spice/count.h"
#include "text/digest.h"

namespace spice {

// A reader derives from this walk and calls `new_cell` at the end of each
// level. The walk does not enter an instance whose cell it knows (cells.cc
// has the rule), so what a reader keeps of a line may depend only on the line,
// the definitions that it finds from its level, and the values of its
// parameters, of its model card and of the `.if` conditions above it.
class CellWalk : public HierarchyWalk {
  public:
    // `netlist` must outlive the walk. `values`: what the reader keeps depends
    // on all the values of the lines and of the model cards; else only on the
    // choice of a model for each MOSFET. Without `share` each instance is read
    // and is a cell of its own, to check the sharing against.
    CellWalk(const Netlist& netlist, bool values, bool share = true,
             const SweepPoint& point = SweepPoint());
    ~CellWalk() override;

    // The walk can run again from another root: the cells stay valid.
    void run(const SubcktDef* root) override;
    using HierarchyWalk::run;
    // Of the level where the last run started
    CellId root() const { return root_; }
    std::size_t cell_count() const { return first_child_.size() - 1; }
    // The instances of each cell in one instance of each of `roots`, these
    // included
    std::vector<Count> copies(const std::vector<CellId>& roots) const;

  protected:
    // The cell of the level that ends (call it in `leave`). `content`: all
    // that the reader keeps for the level; the walk adds its definition and
    // its children. True when the cell is new: the last one.
    bool new_cell(Digest content);
    // The parameters (`child`) of the instance that `line` makes, before the
    // walk enters it or finds its cell
    virtual void passed(const ElementLine& line, const ParamScope& child);
    // The cell of the instance that `line` makes, which the walk read or knew
    virtual void called(const ElementLine& line, CellId cell);

  private:
    // An instance that an X line makes
    struct Child {
        const ElementLine* line = nullptr;
        CellId cell = 0;
    };

    // A level that the walk is reading
    struct Open {
        std::vector<Child> children;
        std::size_t context = 0; // see cells.cc
        ListNumber models = kTopList;
        bool cards_read = false; // a card of an instance reads its parameters
        CellId cell = 0;         // once the level ended
    };

    // How the instances of a definition repeat
    struct Repeats {
        // The contents depend on the path above: no key finds them
        bool reentrant = false;
        // How often the key of an instance was known: looking for the keys of
        // a definition whose instances seldom repeat only takes time.
        std::size_t found = 0;
        std::size_t missed = 0;
        bool by_key() const { return !reentrant && (missed < 4096 || found >= missed / 16); }
    };

    void follow(const ElementLine* line, const SubcktDef& def) override;
    void open_level(const ElementLine* line, const SubcktDef& def, const ActiveBranches& active);
    void add_child(const ElementLine* line, CellId cell);
    Digest::Value key_of(const ElementLine& line, const SubcktDef& def, const ParamScope& child);

    const bool share_;
    Reentrant reentrant_;
    std::unordered_map<const SubcktDef*, Repeats> repeats_;
    ReadFinder reads_;
    Lists models_; // the levels with models
    std::size_t contexts_ = 0;
    std::vector<Open> open_; // the top level first
    CellId root_ = 0;

    template <class T>
    using ByDigest = std::unordered_map<Digest::Value, T, Digest::Hash>;
    ByDigest<CellId> by_key_;
    ByDigest<CellId> by_content_;
    // The children of the cell `k`: from `first_child_[k]` to `first_child_[k + 1]`
    std::vector<CellId> children_;
    std::vector<std::size_t> first_child_{0};
};

} // namespace spice
