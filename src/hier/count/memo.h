// The memo of the counting walk (count.h): the key of a subckt instance,
// the numbers it uses for the definitions seen and the context, and which
// counts are kept.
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

// The number of the list of definitions holding models (and subckts, see
// Lists) that the lines of a level see on its instance path.
using ListNumber = std::size_t;
constexpr ListNumber kTopList = 0; // the top level with its active branches

// Two levels with one list number see the same definitions: a level (a
// definition or an active branch) adds to the list when it has models, or
// (with `subckts`) subckts.
class Lists {
  public:
    explicit Lists(bool subckts = true) : subckts_(subckts) {}

    // `above` plus `level`; a level that adds nothing keeps `above`.
    ListNumber below(ListNumber above, const Level& level);
    ListNumber with_branches(ListNumber above, const Level& level,
                             const std::vector<const Level*>& branches);

  private:
    bool subckts_ = true;
    std::map<std::pair<ListNumber, const Level*>, ListNumber> numbers_;
};

// The context of a level: that of the nearest level at or above it with one
// of its own. Each such instance gets a new number, so two levels with one
// context see the same parameters and definitions from above.
using Context = std::size_t;
constexpr Context kTopContext = 0;
constexpr Context kFirstNewContext = 1;

// The line passes values, or the definition binds parameters, defines
// functions, models or subckts, or has `.if` blocks. Otherwise the levels
// below see what the level above sees.
bool has_own_context(const SubcktCall& x, const SubcktDef& def);

// What the counts of a subckt instance depend on, as bytes (count.cc).
class MemoKey {
  public:
    void add(std::uint64_t number);
    void add(std::string_view text);
    void add(const EvalResult& value); // the value, or the error message
    void add_unbound();                // a name that no level binds

    std::string bytes;
};

// The number that a reader of the counting walk gives to what it counts.
using Use = std::uint32_t;
// How many times a use is met. kCountOverflow: 2^64 - 1 or more.
using Count = std::uint64_t;
constexpr Count kCountOverflow = ~Count{0};
// `a + b`, or kCountOverflow past it.
inline Count add_counts(Count a, Count b) {
    return a > kCountOverflow - b ? kCountOverflow : a + b;
}
// `a * b`, or kCountOverflow past it.
inline Count multiply_counts(Count a, Count b) {
    return a != 0 && b > kCountOverflow / a ? kCountOverflow : a * b;
}
// Uses with their counts, in no order.
using Counts = std::vector<std::pair<Use, Count>>;
using Kept = std::shared_ptr<const Counts>;

// The counts of the subckt instances read, by key.
class Memo {
  public:
    // Never keeps the instances of `reentrant`.
    explicit Memo(std::unordered_set<const SubcktDef*> reentrant);

    bool keeps(const SubcktDef* def) const { return unkept_.count(def) == 0; }
    // Null when not kept.
    Kept find(const SubcktDef* def, const std::string& key);
    // Unless the instances of `def` seldom repeat.
    void keep(const SubcktDef* def, std::string key, Kept counts);

  private:
    struct Uses {
        std::uint64_t found = 0;
        std::uint64_t missing = 0;
    };

    std::unordered_map<std::string, Kept> entries_;
    std::unordered_map<const SubcktDef*, Uses> uses_;
    // Not kept: a path can re-enter them, so their counts depend on the
    // path; or their instances seldom repeat, so keeping them only takes memory.
    std::unordered_set<const SubcktDef*> unkept_;
};

} // namespace spice
