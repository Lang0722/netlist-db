// Lookups by name in the lists of a deck (`.param` lines, `.subckt`
// defaults, X-line overrides, `.param` functions), for one call: a linear
// scan of a short list, and an index of a long one, built at need, so that
// a call that looks up many names costs time linear in the size of the
// deck. Each lookup counts its steps in the budget of the call.
#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

#include "query/model.h"
#include "query/params/budget.h"

namespace spice::query {

// A list with at least this many items (`.param` lines, `.subckt`
// defaults, X-line overrides) gets an index after 16 linear scans in one
// call.
constexpr std::size_t kBigScope = 256;

// A list of definitions of names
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

// The place of a definition of a name: its list and its index there
struct DefAt {
    List list;
    std::uint32_t pos = 0;

    bool operator==(const DefAt& other) const { return list == other.list && pos == other.pos; }
};

// A definition of a name and its place; `param` is null for "none".
struct Listed {
    DefAt at;
    const ParamDef* param = nullptr;
};

// A `.param` line of an `.alter` block
struct AlterParam {
    std::uint32_t alter = 0;
    LocIdx loc;
};

// The lookups by name of one call
class ListIndex {
  public:
    ListIndex(const Database& db, Budget& budget);

    // The last `.param` of the first run named `name` in the body of `def`
    Listed local_param(DefId def, Sym name);
    // The last `.subckt` default of the first run named `name` of `def`
    Listed default_of(DefId def, Sym name);
    // The last override of `name` on the X line `x`
    Listed override_of(DefId holder, std::uint32_t elem, Sym name);

    // The last `.param` function of the first run named `name` of the
    // definition `def` (golden `func_redef`), or null
    const FuncDef* func_of(DefId def, Sym name);
    // The functions of `.alter` blocks that define `name` of `def` again
    std::vector<const FuncDef*> func_alters(DefId def, Sym name);

    // The definitions other than the top level that define the function
    // `name` in the first run, in order, as the id of their set: each set
    // has a small id, so that a memo key holds the set at no cost, and
    // functions defined in the same subckts share one walk. The set 0 is
    // empty.
    std::uint32_t definers(Sym name);
    // The definitions of the set `set`, sorted
    const std::vector<DefId>& definer_set(std::uint32_t set) const { return definer_sets_[set]; }

    // The `.param` lines of `.alter` blocks that define the parameter
    // `name` again (`.alter` lines are at the top level)
    std::vector<AlterParam> alter_params(Sym name);

  private:
    // The lookups in one long list in one call: a count of linear scans,
    // then an index (the last item of the first run of each name)
    struct Scan {
        std::uint32_t scans = 0;
        bool indexed = false;
        std::unordered_map<std::uint32_t, std::uint32_t> last; // by Sym
    };
    // The functions of one definition with one name: the last one of the
    // first run, and those of `.alter` blocks
    struct FuncEntry {
        const FuncDef* last = nullptr;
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
    // The functions of the definitions with long lists of functions
    std::unordered_map<std::uint32_t, FuncsByName> funcs_; // by DefId
    bool has_definers_ = false;
    std::unordered_map<std::uint32_t, std::uint32_t> definers_; // function name -> set
    std::vector<std::vector<DefId>> definer_sets_;
    bool has_alter_params_ = false;
    std::unordered_map<std::uint32_t, std::vector<AlterParam>> alter_params_; // by Sym
};

} // namespace spice::query
