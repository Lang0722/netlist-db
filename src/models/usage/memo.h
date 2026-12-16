// The memo of the counting walk of usage.cc: the key of a subckt instance,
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

// The number of the list of definitions holding models or subckts that the
// lines of a level see on its instance path.
using ListNumber = std::size_t;
constexpr ListNumber kTopList = 0; // the top level with its active branches

// Two levels with one list number find the same definition for each model
// and subckt name.
class Lists {
  public:
    // `above` plus `level` (a definition or an active branch). A level with
    // no models and no subckts adds nothing.
    ListNumber below(ListNumber above, const Level& level);
    ListNumber with_branches(ListNumber above, const Level& level,
                             const std::vector<const Level*>& branches);

  private:
    std::map<std::pair<ListNumber, const Level*>, ListNumber> numbers_;
};

// The context of a level: that of the nearest level at or above it with one
// of its own. Each such instance gets a new number, so two levels with one
// context see the same parameters and definitions from above.
using Context = std::size_t;
constexpr Context kTopContext = 0;
constexpr Context kStartContext = 1; // where a walk from a subckt starts
constexpr Context kFirstNewContext = 2;

// The line passes values, or the definition binds parameters, defines
// functions, models or subckts, or has `.if` blocks. Otherwise the levels
// below see what the level above sees.
bool has_own_context(const SubcktCall& x, const SubcktDef& def);

// What the counts of a subckt instance depend on, as bytes (usage.cc).
class MemoKey {
  public:
    void add(std::uint64_t number);
    void add(std::string_view text);
    void add(const EvalResult& value); // the value, or the error message
    void add_unbound();                // a name that no level binds

    std::string bytes;
};

// MOSFETs by use (a model or an error, by the walk's number for it).
using Counts = std::vector<std::pair<std::uint32_t, std::uint64_t>>;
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
