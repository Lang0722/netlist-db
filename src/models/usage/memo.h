// The memo of the counting walk (usage.cc): the key of a subckt instance
// (what its counts depend on), the numbers that the key uses for the
// definitions seen and for the context, and which counts are kept.
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "spice/eval.h"
#include "spice/netlist.h"

namespace spice {

// The number of a list of definitions that hold models or subckts: those
// that the lines of a level see, on its instance path
using ListNumber = std::size_t;
// The list of the top level (with its active branches), the same for
// every path
constexpr ListNumber kTopList = 0;

// The numbers of the lists of definitions seen on the instance paths
// walked: two levels with the same number find the same definition for
// each model and subckt name
class Lists {
  public:
    // The list that the lines of a level see: `above`, the list of the
    // level above, and `level`, the definition of this level or a branch
    // active in it. A definition with no models and no subckts adds
    // nothing.
    ListNumber below(ListNumber above, const Level& level);
    // `below` for a level with its active branches
    ListNumber with_branches(ListNumber above, const Level& level,
                             const std::vector<const Level*>& branches);

  private:
    // By the number of the list above and the definition added to it
    std::map<std::pair<ListNumber, const Level*>, ListNumber> numbers_;
};

// The context of a level: the nearest level at or above it that has one of
// its own (see `has_own_context`). Each instance that has one gets a new
// number, so two levels with the same context are under the same instance
// of that level, and see the same parameters and definitions from above.
using Context = std::size_t;
constexpr Context kTopContext = 0;
// The instance where a walk from a subckt starts
constexpr Context kStartContext = 1;
// The first context that an instance of the walk gets
constexpr Context kFirstNewContext = 2;

// Whether the instance of `def` that the line `x` makes has a context of
// its own: the line passes values, or the definition binds parameters
// (defaults, `.param`), defines functions, models or subckts, or has `.if`
// blocks. An instance that does none of these changes nothing for the
// levels below it: they see what its level above sees.
bool has_own_context(const SubcktCall& x, const SubcktDef& def);

// What the counts of a subckt instance depend on, as bytes: two instances
// with the same bytes have the same counts (usage.cc says why)
class MemoKey {
  public:
    void add(std::uint64_t number);
    void add(std::string_view text);
    // A value, or the text of the error that computing it gave
    void add(const EvalResult& value);
    // A name that no level binds
    void add_unbound();

    std::string bytes;
};

// How many MOSFETs have each use (a model or an error, by the number that
// the walk gave it), as the memo keeps them
using Counts = std::vector<std::pair<std::uint32_t, std::uint64_t>>;
using Kept = std::shared_ptr<const Counts>;

// The counts of the subckt instances that were read, by their key
class Memo {
  public:
    // A memo that never keeps the instances of `reentrant`
    explicit Memo(std::unordered_set<const SubcktDef*> reentrant);

    // Whether the instances of `def` are kept
    bool keeps(const SubcktDef* def) const { return unkept_.count(def) == 0; }
    // The counts kept for `key`, an instance of `def`, or null
    Kept find(const SubcktDef* def, const std::string& key);
    // Keeps the counts `counts` of an instance of `def`, unless its
    // instances seldom repeat
    void keep(const SubcktDef* def, std::string key, Kept counts);

  private:
    // How often the counts of a definition were found in `entries_`, and
    // how often they were missing
    struct Uses {
        std::uint64_t found = 0;
        std::uint64_t missing = 0;
    };

    std::unordered_map<std::string, Kept> entries_;
    std::unordered_map<const SubcktDef*, Uses> uses_;
    // The definitions whose instances are not kept: a path can re-enter
    // them, so that their counts depend on the path; or almost each one
    // is different (a value passed that differs on every instance and is
    // read below), so that keeping them would only take memory
    std::unordered_set<const SubcktDef*> unkept_;
};

} // namespace spice
