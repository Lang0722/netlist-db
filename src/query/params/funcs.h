// Which function a call of a name uses: a `.param` function of a scope of
// the path, or the built-in function of the name. Memoized for one call.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "query/expr/parse.h"
#include "query/model.h"
#include "query/params/budget.h"
#include "query/params/creation_order.h"
#include "query/params/index.h"
#include "query/params/scope.h"

namespace spice::query {

constexpr std::uint32_t kNoNote = UINT32_MAX;

// What a call of a function name uses, and a caveat on the choice
struct Lookup {
    enum class Kind : std::uint8_t {
        User,    // the `.param` function `func`, defined at the level `level`
        Builtin, // the built-in function of the name
        Nothing, // no function: the note `why` is the reason
    };
    Kind kind = Kind::Builtin;
    std::size_t level = 0;
    const FuncDef* func = nullptr;
    std::uint32_t why = kNoNote;
    // A caveat on the choice: a note (`FuncLookup::note_text`), or kNoNote
    std::uint32_t note = kNoNote;

    static Lookup user(std::size_t level, const FuncDef* func) {
        return {Kind::User, level, func, kNoNote, kNoNote};
    }
    static Lookup builtin() { return {}; }
    static Lookup nothing(std::uint32_t why) { return {Kind::Nothing, 0, nullptr, why, kNoNote}; }

    bool is_user() const { return kind == Kind::User; }
};

// The function lookups of one call, memoized, with their notes
class FuncLookup {
  public:
    FuncLookup(const Database& db, const std::vector<Scope>& scopes, ListIndex& index,
               Budget& budget)
        : db_(db), scopes_(scopes), index_(index), budget_(budget) {}

    // What a call of the function `name` at the level `level`, in a text
    // of the kind `text`, uses, and a caveat on the choice.
    //
    // GLOBAL: the top level first, then the instances down the path, as
    // for a parameter (golden `func_scope`: the own `f` of a subckt loses
    // to the top-level `f`; `func_two_levels_global`: the outer of two
    // instances wins). LOCAL: the nearest definition up the instance path
    // (the level of the call first), then the top level (golden
    // `ovr_self_combo`, `func_three_local`, `func_levels_local`,
    // `func_first_inst_local`). A function defined only in an instance
    // above is visible below it in both modes. In one scope the last
    // definition wins (golden `func_redef`).
    //
    // The creation-order rule: under LOCAL, HSPICE keeps the top-level `f`
    // for a text once an instance that it creates before this one
    // evaluated the same text and found no `f` above it (golden
    // `func_scope_local`, where the top-level `xt` of `leaf` comes before
    // `x1.xl`, `func_sticky_local`, `func_sticky_more_local`,
    // `func_sticky_ovr_local`).
    //
    // A name of a built-in function (`max`, `sgn`, ...): a visible
    // `.param` function of that name hides the built-in, and the built-in
    // is used where none is visible (golden `func_shadow_top`,
    // `func_shadow_sub`, `func_shadow_scope`). With no top-level `.param`
    // function of the name, the instance that HSPICE creates first among
    // those that evaluate the text decides for the later ones, in both
    // modes: when it finds no `.param` function above it, the later ones
    // use the built-in too (golden `func_shadow_scope`: x2.xk.rk = 1k);
    // when it finds one, a later one that finds none makes HSPICE reject
    // the deck (golden `func_shadow_more`, `func_shadow_more_local`).
    //
    // A call in the body of a function takes the nearest definition (the
    // GLOBAL order under GLOBAL), or the built-in, with no creation-order
    // rule (golden `sticky_lazy_local`: x5.xc.rh = 3k, x7.xc.rk = 3k,
    // where the first instance of the subckt that defines the function
    // found the top-level `f`).
    Lookup find(std::size_t level, Sym name, Text text);

    // Whether a `.param` function `name` is visible at `level` for `text`
    bool is_user(std::size_t level, std::string_view name, Text text);

    // The first call in `expr` of a name that is neither a built-in nor a
    // `.param` function visible at `level`; null when there is none
    const Expr* unknown_call(const Expr& expr, std::size_t level, Text text);

    // The text of the note `id`
    const std::string& note_text(std::uint32_t id) const { return notes_[id]; }

  private:
    // Whether an instance that evaluates a text finds no definition of
    // the function above it (see `sticky`)
    struct Sticky {
        enum class Kind : std::uint8_t {
            No,       // there is no such instance
            Instance, // `first` is the first such instance
            Unknown,  // not known, for the reason `why`
        };
        Kind kind = Kind::No;
        std::shared_ptr<const First> first;
        const char* why = "";
    };
    // The instances that a creation-order check looks at, against the
    // instance of the level
    enum class When : std::uint8_t {
        Before, // those that HSPICE creates before it
        // All of them; asked when none before it qualifies, so the one
        // found comes after it
        After,
    };
    // A `.param` function and the level that defines it; `func` is null
    // for "none"
    struct Near {
        std::size_t level = 0;
        const FuncDef* func = nullptr;
    };
    struct FoundKey {
        std::uint32_t level;
        Sym name;
        Text text;
        bool operator==(const FoundKey& other) const;
    };
    struct StickyKey {
        std::uint32_t level;
        Text unit;
        std::uint32_t set;
        When when;
        bool operator==(const StickyKey& other) const;
    };
    struct KeyHash {
        std::size_t operator()(const FoundKey& key) const;
        std::size_t operator()(const StickyKey& key) const;
    };

    const FuncDef* func_at(std::size_t level, Sym name);
    Near nearest(std::size_t level, Sym name);
    std::string what(std::size_t level, Text text) const;
    std::uint32_t note(std::string text);
    bool overrides(ElemAt line, Sym name);

    Lookup declared_name(std::size_t level, Sym name, Text text, Near near, const FuncDef* top);
    Lookup builtin_name(std::size_t level, Sym name, Text text, Near near);
    Sticky sticky(std::size_t level, std::uint32_t set, Text text, When when);
    Sticky walk(std::size_t level, std::uint32_t set, Text text, When when);

    const Database& db_;
    const std::vector<Scope>& scopes_;
    ListIndex& index_;
    Budget& budget_;
    std::unordered_map<FoundKey, Lookup, KeyHash> found_;
    std::vector<std::string> notes_; // the caveats and reasons of the lookups, by id
    std::unordered_map<StickyKey, Sticky, KeyHash> sticky_;
    Reached reached_;
};

} // namespace spice::query
