// The scopes of an instance path, and the kinds of text evaluated in them.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "query/old/ids.h"

namespace spice::query::old {

struct Database;
struct Walk;

// Level 0 is the top level, level `j` the `j`-th instance of the path.
struct Scope {
    DefId def = kRoot;
    // The X line that makes the instance; unset for the top level and for a
    // definition that the load named as the top
    ElemAt x;
    std::string path; // lower case, empty for the top level
};

// Whether `path_scopes` adds the instance of the X line at the end of the path
enum class LastLine : std::uint8_t {
    Holder,   // the scopes end at the definition that holds the last element
    Instance, // they go on into the instance of the last X line, when it binds to a definition
};

// The top level, then each instance of the path. A definition that the load
// named as the top comes after the top level, after the definitions it is
// nested in (outermost first), as the hierarchy analysis does for X lines.
std::vector<Scope> path_scopes(const Database& db, const Walk& walked, LastLine last);

// The kind of the text being evaluated at a level: it gives the scope of the
// own name of an override, and which instances evaluate the text (funcs.h).
struct Text {
    enum class Kind : std::uint8_t {
        // Evaluated by every instance of the definition: an element line,
        // the `m` of an X line, a source word, a top-level text
        Body,
        // A body `.param` or `.subckt` default of `name`: evaluated only by
        // instances whose X line does not override it (golden
        // `func_sticky_ovr_local`)
        Default,
        // An override of `name`, evaluated in the new instance, with `name`
        // itself looked up in the parent (golden `ovr_self_local`)
        Override,
        // A `.param` function body: its calls take the nearest definition,
        // with no creation-order rule (golden `sticky_lazy_local`)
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

    // The text as far as which instances evaluate it: an override does not
    // depend on its name, and a function body counts as a body text.
    Text unit() const {
        if (kind == Kind::Override) return {Kind::Override, kNoSym};
        if (kind == Kind::Default) return *this;
        return body();
    }
};

} // namespace spice::query::old
