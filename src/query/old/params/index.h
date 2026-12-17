// Lookups by name in the lists of a deck (`.param` lines, `.subckt`
// defaults, X-line overrides, `.param` functions), for one call: a linear
// scan of a short list, an index of a long one built at need, so the call
// stays linear in the size of the deck. In one scope the last definition of
// the first run wins (golden `dup_param`, `func_redef`).
#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

#include "query/old/model.h"
#include "query/old/params/budget.h"

namespace spice::query::old {

// A list with at least this many items gets an index after 16 linear scans
// in one call.
constexpr std::size_t kBigScope = 256;

struct List {
    enum class Kind : std::uint8_t {
        Params,    // the `.param` lines of the definition `def`
        Defaults,  // the defaults on the `.subckt` line of `def`
        Overrides, // the parameters of the X line `elem` of `def`
    };
    Kind kind = Kind::Params;
    DefId def;
    std::uint32_t elem = 0; // Overrides

    bool operator==(const List& other) const {
        return kind == other.kind && def == other.def && elem == other.elem;
    }
};

struct DefAt {
    List list;
    std::uint32_t pos = 0;

    bool operator==(const DefAt& other) const { return list == other.list && pos == other.pos; }
};

// `param` is null for "none"
struct Listed {
    DefAt at;
    const ParamDef* param = nullptr;
};

struct AlterParam {
    std::uint32_t alter = 0;
    LocIdx loc;
};

class ListIndex {
  public:
    ListIndex(const Database& db, Budget& budget);

    Listed local_param(DefId def, Sym name);
    Listed default_of(DefId def, Sym name);
    Listed override_of(DefId holder, std::uint32_t elem, Sym name);

    const FuncDef* func_of(DefId def, Sym name); // or null
    // The functions of `.alter` blocks that define `name` of `def` again
    std::vector<const FuncDef*> func_alters(DefId def, Sym name);

    // The id of the set of subckts that define the function `name` in the
    // first run: a small id keeps memo keys cheap, and functions defined in
    // the same subckts share one walk. The set 0 is empty.
    std::uint32_t definers(Sym name);
    // Sorted
    const std::vector<DefId>& definer_set(std::uint32_t set) const { return definer_sets_[set]; }

    // The `.param` lines of `.alter` blocks (top level) that define `name`
    std::vector<AlterParam> alter_params(Sym name);

  private:
    // A count of linear scans of one list, then an index
    struct Scan {
        std::uint32_t scans = 0;
        bool indexed = false;
        std::unordered_map<std::uint32_t, std::uint32_t> last; // by Sym
    };
    struct FuncEntry {
        const FuncDef* last = nullptr; // of the first run
        std::vector<const FuncDef*> alters;
    };
    using FuncsByName = std::unordered_map<std::uint32_t, FuncEntry>;
    struct ListHash {
        std::size_t operator()(const List& list) const;
    };

    Listed last_of(List key, View<ParamDef> list, Sym name);
    const FuncsByName& funcs_by_name(DefId def);
    void build_definers();

    const Database& db_;
    Budget& budget_;
    std::unordered_map<List, Scan, ListHash> scans_;
    // Only for definitions with long lists of functions
    std::unordered_map<std::uint32_t, FuncsByName> funcs_; // by DefId
    bool has_definers_ = false;
    std::unordered_map<std::uint32_t, std::uint32_t> definers_; // function name -> set
    std::vector<std::vector<DefId>> definer_sets_;
    bool has_alter_params_ = false;
    std::unordered_map<std::uint32_t, std::vector<AlterParam>> alter_params_; // by Sym
};

} // namespace spice::query::old
