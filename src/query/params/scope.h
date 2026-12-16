// The scopes of an instance path, and the kinds of text evaluated in them.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "query/ids.h"

namespace spice::query {

struct Database;
struct Walk;

// One level of the scopes of a path: level 0 is the top level, level `j`
// the instance at the `j`-th place of the path.
struct Scope {
    DefId def = kRoot;
    // The X line that makes the instance; none for the top level and for
    // the definition that the load named as the top
    ElemAt x;
    // The instance path, in lower case (empty for the top level)
    std::string path;
};

// Whether `path_scopes` adds the instance that the X line at the end of
// the path makes
enum class LastLine : std::uint8_t {
    Holder,   // the scopes end at the definition that holds the last element
    Instance, // they go on into the instance of the last X line, when it binds to a definition
};

// The scopes of the walked path `walked`: the top level, then each
// instance of the path. When the load named a definition as the top, it
// comes after the top level, and a nested one after the definitions that
// it is written inside, the outermost first, as if instantiated in an
// instance of each (the rule of the analysis of the hierarchy for its X
// lines).
std::vector<Scope> path_scopes(const Database& db, const Walk& walked, LastLine last);

// The kind of the text being evaluated at a level. It gives the scope of
// the own name of an override, and the instances that evaluate the same
// text (funcs.h).
struct Text {
    enum class Kind : std::uint8_t {
        // A text that every instance of the definition of the level
        // evaluates: an element line, the `m` of an X line, a word of a
        // source, a text of the top level
        Body,
        // The body `.param` or the `.subckt` default of `name`: an instance
        // evaluates it only when the X line that makes the instance does
        // not override the name (golden `func_sticky_ovr_local`)
        Default,
        // An override of `name` on the X line that makes the level. It is
        // evaluated in the scope of the new instance, but the name itself
        // is looked up one level up, in the scope of the parent (golden
        // `ovr_scope_local`, `ovr_self_local`). The instances that this
        // line makes evaluate it.
        Override,
        // The body of a `.param` function, at the level of its definition.
        // Its calls take the nearest definition, with no creation-order
        // rule (golden `sticky_lazy_local`: x5.xc.rh, x7.xc.rk).
        Func,
    };
    Kind kind = Kind::Body;
    Sym name = kNoSym; // Default, Override

    static Text body() { return {Kind::Body, kNoSym}; }
    static Text default_of(Sym name) { return {Kind::Default, name}; }
    static Text override_of(Sym name) { return {Kind::Override, name}; }
    static Text func() { return {Kind::Func, kNoSym}; }

    bool is(Kind k) const { return kind == k; }
    bool operator==(Text other) const { return kind == other.kind && name == other.name; }

    // The instances that evaluate the text, as a text: the walk of an
    // override does not depend on the overridden name, and the body of a
    // function is evaluated as a text of the body.
    Text unit() const {
        if (kind == Kind::Override) return {Kind::Override, kNoSym};
        if (kind == Kind::Default) return *this;
        return body();
    }
};

} // namespace spice::query
