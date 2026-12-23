// What the contents of a subckt read, found without evaluating anything: the
// parameters that the key of an instance holds (hier/cells.cc), and the
// subckts that its X lines find above the instance.
//
// A name too many costs only an instance read again, so every word that can be
// a value counts as one: whether `rv` in `R1 a b rv 2m` is the model or the
// value depends on the cards that the instance sees.
#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "models/selector.h"
#include "spice/eval.h"
#include "spice/netlist.h"

namespace spice {

// The parameters, in lower case, that the contents of a subckt (its lines, its
// model cards and the instances under it) read.
struct Reads {
    // Read from the level of the instance or above: the values passed on
    // its line that matter.
    std::unordered_set<std::string> all;
    // Read from above the level of the instance, in a fixed order.
    std::vector<std::string> outside;
    // The parameters of the subckt whose value is a text: a value passed replaces it, so that it
    // is not evaluated.
    std::unordered_set<std::string> texts;
    // A condition compares exactly, so a parameter can have another value
    // there than in an expression.
    bool in_conditions = false;
};

class ReadFinder {
  public:
    // `values`: with what all the values of the element lines and of the
    // model cards read; else only what the choice of a model for a MOSFET
    // reads: its size and the limits of the bins.
    ReadFinder(const Level& top, ParHier parhier, bool values);

    // For an instance of `def` under the end of `path`. Null when not known:
    // its contents call a `.param f(x)` function that a subckt defines, an
    // `.if` branch defines subckts, or the hierarchy is too deep. Two
    // instances get the same Reads when the lines in and under them find the
    // same subckts. `def` must not lead to a cycle of calls (reentrant.h).
    const Reads* reads_on_path(const SubcktDef& def, const InstancePath& path);

    // Whether a model card of `level` or of its `.if` branches reads
    // parameters: those of the instance, also for a line in an instance below.
    bool cards_read(const Level& level);

  private:
    using Names = std::vector<std::string>;
    // Each name once, in the order added.
    struct NameList {
        Names order;
        std::unordered_set<std::string> seen;
        bool in_conditions = false; // a condition read one of them
        // False when `names` is null: not known
        bool add(const Names* names);
    };
    using Definitions = std::vector<const Level*>;
    // A subckt name, as a key, that a line looks up above the instance, and
    // the definition it finds there (null: none)
    using Lookup = std::pair<std::string, const SubcktDef*>;
    // The reads of `def` for the lines that make `lookups` (each name once)
    struct Found {
        std::vector<Lookup> lookups;
        std::unique_ptr<Reads> reads; // null: not known
    };

    // Null for too deep a hierarchy. Valid until the next call.
    const Found* found(const SubcktDef& def, const Definitions& on_path);
    std::unique_ptr<Reads> find_reads(const SubcktDef& def, const Definitions& on_path,
                                      std::vector<Lookup>& lookups);
    bool lines_read(const Level& level, const Definitions& inner, NameList& all,
                    std::vector<Lookup>& lookups);
    bool subckt_reads(const ElementLine& line, const Definitions& inner, NameList& all,
                      std::vector<Lookup>& lookups);
    bool element_reads(const ElementLine& line, NameList& all);
    void add_lookup(const Definitions& inner, const std::string& key, const SubcktDef* def,
                    std::vector<Lookup>& lookups) const;
    const Names* names(ValueRef value);
    const Names* text_names(std::string_view text, bool can_vary = false);
    const Names* card_names(const Level& level);

    const ParHier parhier_;
    const bool values_;
    // The `.param f(x)` functions that a subckt defines. (The body of one that
    // only the top level defines reads the top level, the same everywhere.)
    std::unordered_set<std::string> functions_;
    // The subckt names, as keys, that a definition below the top level
    // defines: only these find another definition from another place.
    std::unordered_set<std::string> scoped_;
    std::unordered_map<const SubcktDef*, std::vector<Found>> found_;
    std::size_t depth_ = 0; // the subckts being read
    // The parameters that an expression, by `can_vary` (parse_expr) and its
    // text, and the cards of a level read; null when not known.
    std::unordered_map<std::string_view, std::unique_ptr<Names>> names_[2];
    std::unordered_map<const Level*, std::unique_ptr<Names>> card_names_;
    const Names no_names_; // those of a number
};

} // namespace spice
