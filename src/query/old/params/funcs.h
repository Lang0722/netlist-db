// Which function a call of a name uses: a `.param` function of a scope of
// the path, or the built-in. Rules measured on HSPICE: golden/NOTES.md,
// "`.param` functions".
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "query/old/expr/parse.h"
#include "query/old/model.h"
#include "query/old/params/budget.h"
#include "query/old/params/creation_order.h"
#include "query/old/params/index.h"
#include "query/old/params/scope.h"

namespace spice::query::old {

constexpr std::uint32_t kNoNote = UINT32_MAX;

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
    // A caveat on the choice (`FuncLookup::note_text`), or kNoNote
    std::uint32_t note = kNoNote;

    static Lookup user(std::size_t level, const FuncDef* func) {
        return {Kind::User, level, func, kNoNote, kNoNote};
    }
    static Lookup builtin() { return {}; }
    static Lookup nothing(std::uint32_t why) { return {Kind::Nothing, 0, nullptr, why, kNoNote}; }

    bool is_user() const { return kind == Kind::User; }
};

// Memoized for one call
class FuncLookup {
  public:
    FuncLookup(const Database& db, const std::vector<Scope>& scopes, ListIndex& index,
               Budget& budget)
        : db_(db), scopes_(scopes), index_(index), budget_(budget) {}

    // The function that a call of `name` at `level`, in a text of the kind
    // `text`, uses.
    // - GLOBAL: the top level first, then down the path (golden
    //   `func_scope`, `func_two_levels_global`). LOCAL: the nearest up the
    //   path, then the top level (golden `ovr_self_combo`,
    //   `func_three_local`, `func_levels_local`, `func_first_inst_local`).
    //   In one scope the last definition wins (golden `func_redef`).
    // - Creation order, under LOCAL: the top-level `f` is kept for a text
    //   once an instance created earlier evaluated it and found no `f`
    //   above it (golden `func_scope_local`, `func_sticky_local`,
    //   `func_sticky_more_local`, `func_sticky_ovr_local`).
    // - A built-in name: a visible `.param` function hides the built-in
    //   (golden `func_shadow_top`, `func_shadow_sub`, `func_shadow_scope`).
    //   With no top-level one, the first instance created decides for the
    //   later ones: if it used the built-in, so do they; if it found a
    //   `.param` function, a later one that finds none is rejected (golden
    //   `func_shadow_more`, `func_shadow_more_local`).
    // - In a function body: the nearest, with no creation-order rule (golden
    //   `sticky_lazy_local`).
    Lookup find(std::size_t level, Sym name, Text text);

    bool is_user(std::size_t level, std::string_view name, Text text);

    // The first call in `expr` that is neither a built-in nor a visible
    // `.param` function, or null
    const Expr* unknown_call(const Expr& expr, std::size_t level, Text text);

    const std::string& note_text(std::uint32_t id) const { return notes_[id]; }

  private:
    // Whether an instance that evaluates a text finds no definition of the
    // function above it (see `sticky`)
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
    // Which instances a creation-order check looks at, against the one of
    // the level
    enum class When : std::uint8_t {
        Before, // those that HSPICE creates before it
        After,  // all; asked when none before qualifies
    };
    // `func` is null for "none"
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
    std::vector<std::string> notes_; // by id
    std::unordered_map<StickyKey, Sticky, KeyHash> sticky_;
    Reached reached_;
};

} // namespace spice::query::old
