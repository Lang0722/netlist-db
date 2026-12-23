// The netlist: the statements of a parsed deck level by level (the top level,
// a `.subckt` body or an `.if` branch), with includes expanded in place, and
// the statements of each `.alter` run. Items point into the parse tree: the
// Deck must outlive the Netlist, and a Netlist must not move while its levels
// are used.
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
    std::string_view text(Span span) const { return text_of(file->text, span); }
};

// An element line (R, C, M, X, ...): `record` gives its kind and its index in
// the lists of `scope`
struct ElementLine {
    const SourceFile* file = nullptr;
    const Scope* scope = nullptr;
    Record record{RecordKind::OtherElement, false, 0};

    RecordKind kind() const { return record.kind; }
    bool has_error() const { return record.has_error; } // see Record
    std::string_view text(Span span) const { return text_of(file->text, span); }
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
    std::string_view name() const { return text(name_span()); }
    // The name as written, with its line
    Span name_span() const;
};

// A line that says what to run, to print or to measure: `record` gives its kind (Analysis,
// Output or Measure) and its index in the lists of `scope`
struct RunLine {
    const SourceFile* file = nullptr;
    const Scope* scope = nullptr;
    Record record{RecordKind::Analysis, false, 0};

    RecordKind kind() const { return record.kind; }
    std::string_view text(Span span) const { return text_of(file->text, span); }
    const Analysis& analysis() const { return scope->analyses[record.index]; }
    const Output& output() const { return scope->outputs[record.index]; }
    const Measure& measure() const { return scope->measures[record.index]; }
    Span name() const; // of the command: `tran`, `print`, `meas`
};

struct SubcktDef;
struct IfBlock;

// The place of an `.if` block in netlist order: how many items of each list of
// its level come before it
struct BlockPlace {
    std::size_t params = 0;
    std::size_t functions = 0;
    std::size_t models = 0;
    std::size_t elements = 0;
    std::size_t options = 0;
    std::size_t analyses = 0;
    std::size_t run_lines = 0;
    std::size_t commands = 0;
    std::size_t connects = 0;
    std::size_t initial_conditions = 0;
    std::size_t nodesets = 0;
    std::size_t data = 0;
};

// The statements of one level: the top level, the body of a `.subckt`, or
// a branch of an `.if` block
struct Level {
    std::vector<Item<KeyValue>> params;
    std::vector<Item<ParamFunction>> functions;
    std::vector<Item<Model>> models;
    std::vector<ElementLine> elements;
    std::vector<Item<Option>> options;
    std::vector<Item<Analysis>> analyses;
    std::vector<RunLine> run_lines; // the analyses again, with the outputs and the measures
    std::vector<Item<Command>> commands;
    std::vector<Item<Span>> globals;
    std::vector<Item<Connect>> connects;
    std::vector<Item<Data>> data;
    std::vector<Item<NodeVoltage>> initial_conditions;
    std::vector<Item<NodeVoltage>> nodesets;
    // The files read at this level, top files and includes, in netlist order
    std::vector<const SourceFile*> files;

    // In netlist order; a later definition of a name replaces an earlier one
    std::vector<SubcktDef> subckts;
    std::vector<IfBlock> blocks; // in netlist order

    // The subckt `name` (any letter case) defined at this level, or null
    const SubcktDef* find_subckt(std::string_view name) const;
    // The same, for a key from `subckt_key` (a caller that looks in several
    // levels makes it once)
    const SubcktDef* find_subckt_key(const std::string& key) const;

    // Index into `subckts` by `subckt_key`
    std::unordered_map<std::string, std::uint32_t> subckt_index;
};

// Where a statement is written: its file and the start of its line
struct WrittenAt {
    const SourceFile* file = nullptr;
    Pos pos;
};

// `.subckt name ports... [key=value...]` with its body
struct SubcktDef {
    const SourceFile* file = nullptr;
    const Subckt* def = nullptr; // the name, the ports and the defaults
    Level body;
    // The definition that this one is written inside; null at the top level
    // (also in an `.if` branch of the top level)
    const SubcktDef* parent = nullptr;
    // The earlier definitions of the name at this level, which this one
    // replaces (HSPICE rejects the deck: golden `dup_subckt`), in netlist order
    std::vector<WrittenAt> replaced;

    std::string_view name() const { return text_of(file->text, def->name); }
};

// One branch of an `.if` block
struct IfBranch {
    bool has_condition = false; // false: the `.else` branch
    std::string_view condition; // the text in the parentheses
    Level level;
};

// `.if (...)` ... `.elseif (...)` ... `.else` ... `.endif`
struct IfBlock {
    BlockPlace at;
    std::vector<IfBranch> branches; // at least one
    const SourceFile* file = nullptr; // the file of the `.if` line
    Pos pos;                          // the `.if` line
};

struct NetlistDiagnostic {
    const SourceFile* file = nullptr;
    Diagnostic diagnostic;
};

struct Netlist {
    // The first run: the deck up to its first `.alter` line
    Level top;
    // The later runs: `alters[k]` holds the statements after the `.alter`
    // line #k+1 up to the next one (HSPICE adds them to the runs before:
    // golden `alter`)
    std::vector<Level> alters;
    std::vector<WrittenAt> alter_lines; // the `.alter` line of each
    // Of the parser and of the build, for the statements the netlist holds,
    // in netlist order
    std::vector<NetlistDiagnostic> diagnostics;
    bool has_errors = false; // one of `diagnostics` is not a warning
    // What can define names that are not here: an encrypted block (`.prot
    // freelib`), a file or a statement that could not be read (one of
    // `diagnostics`), and an `.hdl` line of the first run, whose file has
    // Verilog-A modules
    bool has_encrypted = false;
    bool has_unread = false;
    bool has_hdl = false;
};

// Builds the netlist of `deck`. Includes that expand past 16 copies of every
// file and 1 GiB more are skipped with an error (files that each include the
// next one twice expand to 2^n copies).
Netlist build_netlist(const Deck& deck);
// The Netlist of top file `top` of `deck` alone (a `.lib` section that an
// editor reads for itself)
Netlist build_netlist(const Deck& deck, std::size_t top);

// Whether `top` is that of a library: it holds subckts, and no element line
bool is_library(const Level& top);

// `name` as the key of a subckt: ASCII letters in lower case
std::string subckt_key(std::string_view name);

// The names of the ground, in any letter case (golden `ground_alias`)
constexpr std::string_view kGroundNames[] = {"0", "gnd", "gnd!", "ground"};

// One of `kGroundNames`
bool is_ground_name(std::string_view node);

} // namespace spice
