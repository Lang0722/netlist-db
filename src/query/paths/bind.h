// The lookup contexts of a walk, and how an X line binds in one.
//
// An X line in an instance binds to a nested definition of the definition
// of the instance, else of the nearest lookup scope above it on the path,
// else to the top-level definition of that name (hier.h). A context is
// the list of those scopes, the nearest first, cut to the ones that
// change a lookup (`lookup_context`), so that two instances that bind
// every name the same way have one context.
//
// The hierarchy analysis (hier/search.h) applies the same rule with
// machinery of its own, and the two are kept apart on purpose: it runs
// once at load over every node (definition, context) of the deck, and
// counts its lookups toward its budget, while a walk follows one path at
// query time.
#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "query/model.h"

namespace spice::query {

// The scope that the X lines of one instance bind in: the definition of
// the instance and its lookup context.
struct BindScope {
    DefId def = kRoot;
    // The lookup scopes above the instance that change a lookup, the
    // nearest first. Empty when `def` is not hot (`DefHier::hot`): its X
    // lines bind at the top level.
    std::vector<DefId> context;
};

// The definition that an X line calling `callee` binds to in an instance
// of `def` with the lookup context `context`: a nested definition of
// `def`, else of the nearest scope of the context, else the top-level
// one. kNoDef when no definition of the name is visible.
DefId bind_in(const Database& db, DefId def, const std::vector<DefId>& context, Sym callee);

// The scope of the instance of `target` that an X line of an instance
// with the scope `scope` makes
BindScope child_scope(const Database& db, const BindScope& scope, DefId target);

// The lookup context that an instance of `def` with the context `context`
// gives to the instances of hot definitions that its X lines make. False
// when `def` is no lookup scope: they get `context` itself.
bool context_below(const Database& db, DefId def, const std::vector<DefId>& context,
                   std::vector<DefId>& below);

// The lookup context of the root `root`: a nested `top` sees the
// definitions that it is written inside, as if it were instantiated in an
// instance of each, the nearest first (golden/NOTES.md, "Choices not
// probed").
std::vector<DefId> root_context(const Database& db, DefId root);

// The lookup contexts of one walk, each kept once. The id of the empty
// context is 0.
class WalkContexts {
  public:
    WalkContexts() : list_(1) {}

    // The id of `context`, which is added when it is new
    std::uint32_t id(std::vector<DefId> context);
    const std::vector<DefId>& get(std::uint32_t id) const { return list_[id]; }
    // The number of scopes in all the contexts
    std::size_t cells() const { return cells_; }

  private:
    struct Hash {
        std::size_t operator()(const std::vector<DefId>& context) const;
    };
    std::vector<std::vector<DefId>> list_; // by id
    std::unordered_map<std::vector<DefId>, std::uint32_t, Hash> ids_;
    std::size_t cells_ = 0;
};

} // namespace spice::query
