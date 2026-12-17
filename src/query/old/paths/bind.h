// The lookup contexts of a walk, and how an X line binds in one. A context
// lists the scopes above an instance that change a lookup, nearest first,
// so two instances that bind every name the same way share one context.
// hier/search.h applies the same rule over the whole deck, under a budget.
#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "query/old/model.h"

namespace spice::query::old {

// Where the X lines of one instance bind
struct BindScope {
    DefId def = kRoot;
    // Empty when `def` is not hot (`DefHier::hot`): its X lines bind at the
    // top level
    std::vector<DefId> context;
};

// A nested definition of `def`, else of the nearest scope of `context`,
// else the top-level one; kNoDef when none is visible
DefId bind_in(const Database& db, DefId def, const std::vector<DefId>& context, Sym callee);

BindScope child_scope(const Database& db, const BindScope& scope, DefId target);

// The context that an instance of `def` gives to the hot instances it
// makes. False when `def` is no lookup scope: they get `context` itself.
bool context_below(const Database& db, DefId def, const std::vector<DefId>& context,
                   std::vector<DefId>& below);

// A nested `top` sees its text parents, nearest first, as if instantiated
// inside each (golden/NOTES.md, "Choices not probed")
std::vector<DefId> root_context(const Database& db, DefId root);

// Each context kept once; the empty context has id 0
class WalkContexts {
  public:
    WalkContexts() : list_(1) {}

    std::uint32_t id(std::vector<DefId> context);
    const std::vector<DefId>& get(std::uint32_t id) const { return list_[id]; }
    // The scopes in all the contexts
    std::size_t cells() const { return cells_; }

  private:
    struct Hash {
        std::size_t operator()(const std::vector<DefId>& context) const;
    };
    std::vector<std::vector<DefId>> list_; // by id
    std::unordered_map<std::vector<DefId>, std::uint32_t, Hash> ids_;
    std::size_t cells_ = 0;
};

} // namespace spice::query::old
