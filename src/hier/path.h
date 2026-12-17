// Instance and element paths (`x1.x2.m3`), read from a root as HSPICE names
// the instances (golden/NOTES.md, "Instance, element and node names"). An
// instance or element name can hold a `.`, so a path can have more than one
// reading, and two instances can get one full name: HSPICE creates the
// instances breadth-first, level by level, in a level by the order of the
// parents and in a parent by line order, and gives a full name to the
// instance it creates first (golden `hier_dotted_collision_order`); the
// others keep their names below it (`hier_dotted_collision_below`).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "hier/instance.h"
#include "models/selector.h"
#include "spice/levels.h"
#include "spice/models.h"
#include "spice/netlist.h"

namespace spice {

namespace dspf {
class DspfFiles;
class IncludedDspf;
struct ParasiticLine;
} // namespace dspf

// What a path names when it names more than one element.
enum class PathWant {
    // The element rule (the device of the first instance with the full name
    // before the last `.`; golden `elem_dotted_name_collision`), else the
    // instance rule.
    Element,
    // The instance rule (the X line of the instance created first that the
    // whole path names; golden `hier_dotted_collision_order`), else the
    // element rule.
    Instance,
};

// How the end of a path was chosen.
enum class PathPick {
    Root,         // the path is empty or `.`
    ElementRule,  // see PathWant
    InstanceRule, // see PathWant
    // Neither rule names an element: a device with a `.` in its name, in the
    // first instance with its own full name (not probed: HSPICE may not find it).
    DottedName,
};

// A reading of a path through the levels that an included DSPF flattens
// (golden/NOTES.md, "Hierarchical DSPF names"; a reading of this tool, not
// probed in HSPICE). Such a DSPF names the devices and nets of the levels
// below by paths joined by its divider (`MXB0/XI0/MN1`), so a path such as
// `xtop.xb0.xi0.mn1` names no element as written. The literal reading comes
// first; then, from the deepest `.` to the root, an instance whose netlist a
// DSPF is:
//   1. the rest of the path joined by its divider, the longest run of names
//      first, as written, then with the element letter in front
//      (`xtop.mxb0/xi0/mn1`); a shorter run must end at an X line that the
//      path goes on through;
//   2. for PathWant::Instance, the names of that instance that start with
//      the rest so joined (`xtop.xb0`: the names `xb0/...` of `xtop`);
//   3. a parasitic line of the DSPF named by the rest (`xtop.r1`), at the
//      deepest instance that the path names.
struct FlatReading {
    enum class Kind : std::uint8_t {
        None,    // the path is read as written
        Element, // reading 1: `FoundPath::path` is the path as read
        // Reading 2: the names that start with `prefix` in the instance that
        // the FoundPath names (its last level)
        Names,
        // Reading 3: `FoundPath::parasitic`, in the instance that the
        // FoundPath names (its last level)
        Parasitic,
    };
    Kind kind = Kind::None;
    const dspf::IncludedDspf* dspf = nullptr;
    std::size_t at = 0; // where the names below the instance start in the path asked
    std::string prefix; // Names: in lower case, ending with the divider
};

// The parameters and active branches of a level that a FoundPath owns.
struct LevelScope {
    ParamScope scope;
    ActiveBranches active;
};

// One level of a found path.
struct PathStep {
    // The X line that makes it; null for the top level and the levels of the root.
    const ElementLine* line = nullptr;
    const SubcktDef* def = nullptr; // null for the top level
    // The length of its full name in the path (0 for the levels of the root).
    std::size_t name_length = 0;
    // The instances that have its full name, this one (created first)
    // included: more than one with names that hold a `.`.
    std::size_t sharing = 1;
};

struct FoundPath {
    // The top level, the text parents of the root (outermost first), the
    // root, then each instance on the path. `PathLevel::models` is not set
    // (Selector::enter sets it).
    InstancePath levels;
    std::vector<PathStep> steps; // one for each level
    std::size_t root_levels = 1; // the levels before the first instance on the path
    std::vector<std::unique_ptr<LevelScope>> scopes; // what `levels` points to past the top

    // The line that the path names; null when it names the root.
    const ElementLine* element = nullptr;
    // When `element` is an X line: the definition it binds to (null when none
    // is visible). `makes_instance`: the last level is the instance it makes;
    // else `not_followed` says why it makes none.
    const SubcktDef* binds_to = nullptr;
    bool makes_instance = false;
    SelectError not_followed;

    PathPick pick = PathPick::Root;
    // The elements that the whole path names, in every instance whose full
    // name it starts with (more than one with names that hold a `.`).
    std::size_t named = 0;
    // DottedName: an instance has the full name before the last `.` (the
    // first one has no element of the name after it).
    bool has_owner = false;
    std::string path; // trimmed, in lower case
    FlatReading flat;
    const dspf::ParasiticLine* parasitic = nullptr; // FlatReading::Kind::Parasitic

    // The level that holds `element`.
    std::size_t element_level() const { return levels.size() - (makes_instance ? 2 : 1); }
};

struct PathError {
    enum class Kind {
        EndsWithDot,   // no element after the last `.`
        NoSuchName,    // no element of the instance at `at` continues the path
        NotAnInstance, // `line`, a device, continues the path and does not end it
        // `line`, an X line, continues the path and does not end it, and
        // makes no instance (`error`: NoSubckt, NodeCount, Recursive, TooDeep)
        NotFollowed,
        // `line` is in a later instance (of `def`) with the full name before
        // `at`; the one HSPICE created first (of `owner`) has no element of
        // that name (golden `hier_dotted_collision_hidden`).
        Hidden,
        // More than `budget` instances and lookup scopes have full names
        // that start the path (PathFinder::DefFacts).
        TooManyReadings,
        // `parasitic`, a parasitic line of `dspf`, continues the path and
        // does not end it (`x.r1` is a resistor, not a subckt instance)
        ParasiticNotInstance,
        // The parasitic lines of `dspf` cannot be read again (`read_error`)
        DspfUnreadable,
    };
    Kind kind = Kind::NoSuchName;
    // Where the name of `line`, or the name not found, starts in the path.
    std::size_t at = 0;
    // The definition of the instance where the path stops (null: the top level).
    const SubcktDef* def = nullptr;
    const ElementLine* line = nullptr;
    SelectError error;                   // NotFollowed
    const SubcktDef* owner = nullptr;    // Hidden
    std::vector<std::string_view> names; // NoSuchName: the names of the elements there
    // NoSuchName at a level whose netlist is an included DSPF: its parasitic
    // lines have more names. ParasiticNotInstance, DspfUnreadable: the DSPF.
    const dspf::IncludedDspf* dspf = nullptr;
    const dspf::ParasiticLine* parasitic = nullptr;
    std::string read_error; // DspfUnreadable
    std::size_t budget = 0; // TooManyReadings
    bool changed = false;   // DspfUnreadable: the file is not the one read first
};

// Reads paths; keeps an index of the element names of each level it reads.
class PathFinder {
  public:
    // `netlist` and `top`, its top level, must outlive the finder and what
    // it finds. With `dspf`, a path is also read through the levels that its
    // included DSPFs flatten (FlatReading).
    PathFinder(const Netlist& netlist, const TopLevel& top, dspf::DspfFiles* dspf = nullptr);

    // `path` from `root` (null: the top level; see HierarchyWalk::run), in
    // any letter case, with white space around it; empty or `.` names the
    // root. An X line makes an instance as in the walk (instance.h).
    bool find(const SubcktDef* root, std::string_view path, PathWant want, FoundPath& found,
              PathError& error);

  private:
    // The lines of a level without `.if` blocks: (hash of the name in lower
    // case, index), sorted, and the length of the longest name.
    struct NameIndex {
        std::vector<std::pair<std::uint64_t, std::uint32_t>> names;
        std::size_t longest = 0;
    };
    // What the search reads of the definitions, found at the first path.
    // Instances that agree on their place, definition, lookup context,
    // open cyclic definitions and lookup scope are kept once (PathSearch),
    // so the readings of a path do not multiply.
    struct DefFacts {
        // The names (subckt_key) defined below the top level
        std::unordered_set<std::string> nested;
        // The definitions whose X lines, or those below them, can call a
        // nested name: only their instances need a lookup context
        std::unordered_set<const SubcktDef*> hot;
        // The definitions that can be inside an instance of themselves, by
        // the names of their X lines in any scope
        std::unordered_set<const SubcktDef*> cyclic;
        // The most instances and lookup scopes of one path: 4 for each
        // definition and line, and 4000000 more (as the old query engine)
        std::size_t budget = 0;
    };
    friend class PathSearch;

    const DefFacts& defs();

    const NameIndex& names_of(const Level& level);
    bool literal(const SubcktDef* root, std::string_view full, PathWant want, FoundPath& found,
                 PathError& error);
    bool flattened(const SubcktDef* root, std::string_view full, PathWant want, FoundPath& found,
                   PathError& error);

    const Netlist& netlist_;
    const TopLevel& top_;
    dspf::DspfFiles* dspf_ = nullptr;
    std::unordered_map<const Level*, NameIndex> names_;
    std::unique_ptr<DefFacts> defs_;
};

} // namespace spice
