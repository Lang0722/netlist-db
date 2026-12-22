// What the lookups of a deck read and keep between them: the levels of the
// tables as Netlist levels, the contexts of each level, the element line at a
// place, and the model cards that a context sees. One answer at a time
// (LanguageDeck::lock).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "elab/card_finder.h"
#include "elab/rcl_line.h"
#include "language/contexts.h"
#include "language/deck.h"
#include "models/selector.h"
#include "netlist/level_nets.h"

namespace spice::language {

// The `len` bytes from `start` of a file
inline Span span_at(std::size_t start, std::size_t len) { return Span(start, start + len, 1); }

// The definition that a place names: a written name, by its file and span
struct Target {
    enum class Kind { Subckt, Model, Param, Function, Port, Argument, File };
    Kind kind = Kind::Subckt;
    std::uint32_t file = 0;
    Span name;

    bool operator==(const Target& other) const {
        return kind == other.kind && file == other.file && name.start == other.name.start;
    }
};

// An X line and the definition that holds it (null: the top level)
struct Caller {
    const ElementLine* line = nullptr;
    const SubcktDef* owner = nullptr;
};

class Reader {
  public:
    explicit Reader(const LanguageDeck& deck);

    // Takes the facts as they are now, for the answer that starts.
    void begin_answer();
    // Null until the deck is evaluated
    const HierFacts* facts() const { return facts_; }

    const LanguageDeck& deck() const { return deck_; }
    const editor::Document& document() const { return deck_.document(); }
    std::string_view text(std::uint32_t file, Span span) const;

    // ------------------------------------------------------------ levels

    // The level of a cell that holds `level`: a subckt body, a top level or
    // an `.alter` run (an `.if` branch is of the level around it)
    std::uint32_t cell_of(std::uint32_t level) const;
    // The branches between `level` and its cell, the outermost first
    std::vector<const Level*> branches_of(std::uint32_t level) const;
    // The level of the tables that is the Netlist level `level`
    std::uint32_t level_of(const Level& level) const;
    // The level that holds byte `offset` of `file`: the innermost extent
    // around it, else the level the file was read into; editor::kNone if none
    std::uint32_t level_at(std::uint32_t file, std::size_t offset) const;
    // The definition whose name holds byte `offset` of `file` (its end
    // too); editor::kNone if none
    std::uint32_t def_at(std::uint32_t file, std::size_t offset);
    // The index of `file` in the deck
    std::uint32_t file_of(const SourceFile* file) const;
    // The definition of the tables that `def` is
    std::uint32_t def_of(const SubcktDef& def) const;

    // ---------------------------------------------------------- contexts

    // Whether the contexts of `level` are those of the hierarchy facts
    bool needs_facts(std::uint32_t level) const;
    // The contexts of `level`: with the facts when they are computed
    Contexts& contexts(std::uint32_t level);
    // The netlist that holds `level`
    const Netlist& netlist_of(std::uint32_t level) const;

    // ----------------------------------------------------- what is read

    // The element line of `level` whose name starts at or before `offset`
    // of `file`, the last such
    const ElementLine* element_at(std::uint32_t level, std::uint32_t file,
                                  std::size_t offset) const;
    // The model cards that a MOSFET line at the end of `context` can use
    // for `name`: the card of the name, or the cards of its bins, of the
    // nearest level that has one (models/selector.h)
    std::vector<const Item<Model>*> mos_cards(Context& context, std::uint32_t level,
                                              std::string_view name);
    // The card of a line of `kind` named `name` on `path`, and the card named
    // `name` (`level`: where), with the card finder of the session
    LineCard line_card(const InstancePath& path, RecordKind kind, std::string_view name);
    // The words of the R, C or L line `line` at the end of `path`
    RclReading rcl_line(const InstancePath& path, const ElementLine& line);
    const Item<Model>* find_card(const InstancePath& path, std::string_view name,
                                 std::size_t& level);
    // The parasitic line of an included DSPF on line `line` (from 0) of
    // `file`, which the parser read without it: the name of its element and
    // where the name starts on the line. False for none.
    bool parasitic_at(std::uint32_t file, std::uint32_t line, std::string& name,
                      std::size_t& column) const;
    // The `.connect` joins of the cell `cell`
    const ConnectJoins& joins(std::uint32_t cell);
    // The `.global` nets of the netlist of `level`
    const GlobalNets& globals(std::uint32_t level);

    // The X lines with a binding to `def` on some path from the root, by the
    // definition that holds them (the top level first)
    const std::vector<Caller>& callers(const SubcktDef& def);

  private:
    // The query session on the deck's own Netlist, whose readers the
    // lookups share with its answers
    const query::Session& session() const { return *deck_.session()->session; }
    void read_contexts(std::uint32_t level, Contexts& found);
    // At most `max` instance paths of `def` from the top level
    std::vector<std::vector<Step>> chains(const SubcktDef& def, std::size_t max,
                                          std::size_t& budget,
                                          std::vector<const SubcktDef*>& open);
    Run& run(std::size_t netlist, std::size_t alter);

    const LanguageDeck& deck_;
    const HierFacts* facts_ = nullptr;
    std::unordered_map<const SourceFile*, std::uint32_t> files_;
    std::unordered_map<const Level*, std::uint32_t> levels_;
    std::unordered_map<const SubcktDef*, std::uint32_t> defs_;
    std::unordered_map<std::size_t, GlobalNets> globals_; // by netlist
    std::unordered_map<std::uint32_t, Contexts> contexts_;
    // By file: the definitions in the order of their names
    std::vector<std::vector<std::uint32_t>> defs_by_file_;
    std::unordered_map<std::uint32_t, ConnectJoins> joins_;
    std::vector<std::pair<std::pair<std::size_t, std::size_t>, std::unique_ptr<Run>>> runs_;
    // By netlist, for the `.lib` sections; the session has the one of the deck
    std::vector<std::unique_ptr<Selector>> selectors_;
    bool have_callers_ = false;
    std::unordered_map<const SubcktDef*, std::vector<Caller>> callers_;
};

} // namespace spice::language
