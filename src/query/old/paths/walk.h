// Instance paths (`x1.x2.m3`), found as HSPICE names the instances. An
// instance name can hold a `.`, so two instances can get one full name: the
// one HSPICE creates first (breadth-first) owns it (golden
// `hier_dotted_collision`). Rules measured on HSPICE: golden/NOTES.md,
// "Instance, element and node names".
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/old/paths/bind.h"

namespace spice::query::old {

// One instance on a walked path
struct PathLevel {
    BindScope scope;
    ElemAt x;                    // the X line that makes it; none for the root
    std::size_t name_length = 0; // of its full name in the path (0 for the root)

    DefId def() const { return scope.def; }
};

struct Walk {
    enum class End : std::uint8_t {
        Root,     // the path is empty: it names the root
        Element,  // a device, or an X line with no visible definition
        Instance, // an X line that binds, and the instance that it makes
    };
    struct Line {
        ElemAt at;
        DefId binding = kNoDef; // kNoDef: a device, or an X line with no visible definition
    };

    // The instances that hold the elements of the path, the root first
    std::vector<PathLevel> levels;
    End end = End::Root;
    // Element: in the definition of the last level, or kept after the load
    // (kept.h)
    std::uint32_t end_elem = 0;
    PathLevel end_instance; // Instance: the instance that the X line at the end makes
    std::string path;       // in lower case
    // Other instances or elements with a full name on the path
    std::vector<std::string> caveats;

    // Not set for the root
    ElemAt element() const;
    // kNoDef when the path names an element that makes no instance
    DefId scope_def() const;
    // Turns the walk of an instance (or the root) into that of its element
    void to_element(std::uint32_t elem, std::string_view name);
    // kNoDef unless the end is an X line with a visible definition
    DefId binding() const;
    // The root first, then each instance, then the one the path names
    std::vector<DefId> instance_defs() const;
    // The X lines, then the element at the end
    std::vector<Line> lines() const;
};

// What a path names when it names more than one element
enum class Want : std::uint8_t {
    // The HSPICE element rule first (the device in the first instance with
    // the full name before the last `.`; golden `elem_dotted_name_collision`),
    // else the instance rule
    Element,
    // The instance rule (the first instance created with that full name),
    // else a device
    Instance,
};

// Any letter case; an empty path or `.` is the root. When more than one
// instance or element gets a full name on the path, the walk has a caveat.
// A path that names nothing as written is read through the levels that an
// included DSPF flattens (flat.h).
bool walk(const Database& db, std::string_view path, Want want, Walk& walked, QueryError& error);

// Only then can two instances get one full name, so a path built from X
// line names needs a walk to see which instance it names
bool has_dotted_instances(const Database& db);

} // namespace spice::query::old
