// The netlist: the statements of a parsed deck, level by level.
//
//     spice::Deck deck = spice::parse_deck({"top.sp"});
//     spice::Netlist netlist = spice::build_netlist(deck);
//
// The parse tree (tree.h) has one Scope for each file. The netlist follows
// the `.include` and `.lib` lines: the statements of an included file are
// in the level that includes it, at the place of the include line. So a
// Level is the top level of the circuit, or the body of a `.subckt`, as
// HSPICE sees it:
//
// - the statements of a level, each kind in netlist order;
// - its `.subckt` definitions, by name (a later definition of a name
//   replaces an earlier one);
// - its `.if` blocks, each with its branches. A branch is a Level too.
//   Which branch is active depends on the parameters: see levels.h.
//
// The netlist of a file ends at its first `.alter` line: what follows
// describes other runs, and is not added.
//
// Nothing is copied: an Item points at a record of the parse tree, so the
// Deck must live as long as the Netlist. A Netlist must not be moved while
// pointers to its levels are in use.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "spice/diagnostic.h"
#include "spice/tree.h"

namespace spice {

// A record of the parse tree, with the file that holds its text
template <class T>
struct Item {
    const SourceFile* file = nullptr;
    const T* record = nullptr;

    const T* operator->() const { return record; }
    const T& operator*() const { return *record; }
    // The characters of `span`, a span of this record
    std::string_view text(Span span) const { return text_of(file->text, span); }
};

// An element line (R, C, M, X, ...): `record` says its kind and its place
// in the lists of `scope`
struct ElementLine {
    const SourceFile* file = nullptr;
    const Scope* scope = nullptr;
    Record record{RecordKind::OtherElement, 0};

    RecordKind kind() const { return record.kind; }
    std::string_view text(Span span) const { return text_of(file->text, span); }
    // The record of the line, by its kind():
    // Resistor, Capacitor or Inductor
    const Passive& passive() const;
    // VoltageSource or CurrentSource
    const Source& source() const;
    const Mosfet& mosfet() const { return scope->mosfets[record.index]; }
    const Bjt& bjt() const { return scope->bjts[record.index]; }
    const Diode& diode() const { return scope->diodes[record.index]; }
    const SubcktCall& subckt_call() const { return scope->subckt_calls[record.index]; }
    const ControlledSource& controlled_source() const {
        return scope->controlled_sources[record.index];
    }
    const MutualInductor& mutual_inductor() const { return scope->mutual_inductors[record.index]; }
    const OtherElement& other_element() const { return scope->other_elements[record.index]; }
    // The name of the element (`M1`), whatever its kind
    std::string_view name() const;
};

struct SubcktDef;
struct IfBlock;

// How many items of each list of a level come before an `.if` block: its
// place in the netlist order
struct BlockPlace {
    std::size_t params = 0;
    std::size_t functions = 0;
    std::size_t models = 0;
    std::size_t elements = 0;
    std::size_t options = 0;
    std::size_t commands = 0;
};

// The statements of one level: the top level, the body of a `.subckt`, or
// a branch of an `.if` block
struct Level {
    std::vector<Item<KeyValue>> params;
    std::vector<Item<ParamFunction>> functions;
    std::vector<Item<Model>> models;
    std::vector<ElementLine> elements;
    std::vector<Item<Option>> options;
    std::vector<Item<Command>> commands;
    std::vector<Item<Span>> globals;
    std::vector<Item<Connect>> connects;
    std::vector<Item<Data>> data;
    std::vector<Item<NodeVoltage>> initial_conditions;
    std::vector<Item<NodeVoltage>> nodesets;

    // The `.subckt` definitions, in the order of the netlist
    std::vector<SubcktDef> subckts;
    // The `.if` blocks, in the order of the netlist
    std::vector<IfBlock> blocks;
    // How many `.alter` lines ended this level (0 or more)
    std::size_t alter_runs = 0;

    // The definition of the subckt `name` (in any letter case) at this
    // level, or null
    const SubcktDef* find_subckt(std::string_view name) const;
    // The same, for a name that `subckt_key` already gave: for a caller
    // that looks in several levels
    const SubcktDef* find_subckt_key(const std::string& key) const;

    // The place of `subckts` by name in lower case (for the build)
    std::unordered_map<std::string, std::uint32_t> subckt_index;
};

// `.subckt name ports... [key=value...]` with its body
struct SubcktDef {
    const SourceFile* file = nullptr;
    const Subckt* def = nullptr; // the name, the ports and the defaults
    Level body;

    std::string_view name() const { return text_of(file->text, def->name); }
};

// One branch of an `.if` block
struct IfBranch {
    bool has_condition = false;  // false: the `.else` branch
    std::string_view condition;  // the text in the parentheses
    Level level;
};

// `.if (...)` ... `.elseif (...)` ... `.else` ... `.endif`
struct IfBlock {
    BlockPlace at;
    std::vector<IfBranch> branches; // at least one
    const SourceFile* file = nullptr; // the file of the `.if` line
    Pos pos;                          // the `.if` line
};

// A diagnostic of the netlist, with its file
struct NetlistDiagnostic {
    const SourceFile* file = nullptr;
    Diagnostic diagnostic;
};

struct Netlist {
    Level top;
    // The diagnostics of the statements that the netlist holds (those of
    // the parser, and those of the build: an `.if` without `.endif`, an
    // include cycle, ...), in the order of the netlist
    std::vector<NetlistDiagnostic> diagnostics;
    // Whether one of `diagnostics` is not a warning
    bool has_errors = false;
};

// Builds the netlist of `deck`. The includes it follows can expand to 16
// copies of every file and 1 GiB more: past that, includes are skipped
// with an error (files that each include the next one twice expand to 2^n
// copies).
Netlist build_netlist(const Deck& deck);

// `name` as the key of a subckt: ASCII letters in lower case
std::string subckt_key(std::string_view name);

} // namespace spice
