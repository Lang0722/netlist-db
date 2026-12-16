// Instance paths (`x1.x2.m3`), found as HSPICE names the instances.
//
// An instance name can hold a `.` (`X0.AAA`), so a path is not split at
// every `.`, and two instances can get one full name. HSPICE creates the
// instances breadth-first: level by level, in a level by the order of the
// parent instances, and in a parent by the order of the X lines. The
// instance that it creates first gets the full name; HSPICE lists a later
// one as circuit `.` (golden `hier_dotted_collision`,
// `hier_dotted_collision_deep`, `hier_dotted_collision_order`,
// `hier_dotted_collision_order_rev`, `hier_dotted_collision_xline_order`).
// The instances below the later one still get full names from that name
// (`hier_dotted_collision_below`).
//
// HSPICE finds an element by splitting its path at the last `.`: the
// first instance created with the full name before it, then the element
// of that name in it (golden `elem_dotted_name_collision`,
// `elem_dotted_name_collision_rev`). So a device that only a later
// instance with that full name holds is not found
// (`hier_dotted_collision_hidden`).
//
// `walk` searches the instances whose full names are prefixes of the path
// in creation order (search.cc). Each X line on the path binds to its
// definition along the path (bind.h).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/paths/bind.h"

namespace spice::query {

// One instance on a walked path
struct PathLevel {
    BindScope scope;
    // The X line that makes it; none for the root
    ElemAt x;
    // The length of its full name in the path (0 for the root)
    std::size_t name_length = 0;

    DefId def() const { return scope.def; }
};

// A walked instance path
struct Walk {
    // What the path ends at
    enum class End : std::uint8_t {
        Root,     // the path is empty: it names the root
        Element,  // an element that makes no instance: a device, or an X line with no visible
                  // definition
        Instance, // an X line that binds to a definition, and the instance that it makes
    };
    // An element of the path, and the definition that it binds to (kNoDef:
    // a device, or an X line with no visible definition)
    struct Line {
        ElemAt at;
        DefId binding = kNoDef;
    };

    // The instances on the path that hold its elements, the root first
    std::vector<PathLevel> levels;
    End end = End::Root;
    // Element: the element, in the definition of the last level, or kept
    // after the load (kept.h)
    std::uint32_t end_elem = 0;
    PathLevel end_instance;     // Instance: the instance that the X line at the end makes
    std::string path;           // in lower case
    // Other instances or elements with a full name on the path
    std::vector<std::string> caveats;

    // The element that the path names; not set for the root
    ElemAt element() const;
    // The definition of the instance (or of the root) that the path
    // names; kNoDef when it names an element that makes no instance
    DefId scope_def() const;
    // Makes this walk, of an instance or of the root, the walk of the
    // element `elem` (named `name`) of its definition.
    void to_element(std::uint32_t elem, std::string_view name);
    // The definition that the element at the end binds to, when it is an
    // X line with a visible definition; else kNoDef
    DefId binding() const;
    // The definitions of the instances on the path, the root first, and
    // of the instance that the path names
    std::vector<DefId> instance_defs() const;
    // The elements of the path in order: the X lines, then the element at
    // the end
    std::vector<Line> lines() const;
};

// What a path names when it names more than one element
enum class Want : std::uint8_t {
    // An element (`element_info`, `resolve_element`): the element rule of
    // HSPICE first (the device of that name in the first instance with
    // the full name before the last `.`), else the instance rule.
    Element,
    // A scope: the instance rule (the X line of the first instance
    // created with that full name), else a device.
    Instance,
};

// Walks the instance path `path` from the root (any letter case; an empty
// path or `.` is the root).
//
// The search goes through the instances whose full names are prefixes of
// the path, in the creation order of HSPICE: at each one, the elements of
// its definition whose name is a prefix of the rest of the path that ends
// at a `.` or at the end, in the order of the lines. The first instance
// with a full name owns it. The search keeps the later instances with a
// full name, because the instances below them get full names too. When
// more than one instance or element gets a full name on the path, the
// walk has a caveat. With no element, the error comes from the first
// instance with the longest full name.
//
// A path that names nothing as written is read through the levels that
// an included DSPF flattens, when the deck has one (flat.h).
bool walk(const Database& db, std::string_view path, Want want, Walk& walked, QueryError& error);

// Whether the name of an X line of the deck holds a `.`. Only then can
// two instances get one full name: a caller that builds a path from the
// names of X lines asks this before it walks the path to see which
// instance it names.
bool has_dotted_instances(const Database& db);

} // namespace spice::query
