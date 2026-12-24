// What the lookups of a deck read and keep between them: the levels of the
// tables as Netlist levels, the contexts of each level, the element line at a
// place, and the model cards that a context sees. One answer at a time: only
// the loop of the server asks (lsp/session.h).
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

// Words of a file that follow each other in `File::sites`
struct SiteRun {
    std::uint32_t file = 0;
    const editor::Site* first = nullptr;
    const editor::Site* last = nullptr; // after the last one

    const editor::Site* begin() const { return first; }
    const editor::Site* end() const { return last; }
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
    // The words of the lines of `cell`, in the order of the files and their texts
    const std::vector<SiteRun>& sites_of(std::uint32_t cell);
    // The index of `file` in the deck
    std::uint32_t file_of(const SourceFile* file) const;

    // ---------------------------------------------------------- contexts

    // Whether the contexts of `level` are those of the hierarchy facts
    bool needs_facts(std::uint32_t level) const;
    // The contexts of `level`: with the facts when they are computed
    Contexts& contexts(std::uint32_t level);

    // ----------------------------------------------------- what is read

    // The path of `context` with the models of its levels, for a look-up of a card
    // (elab/card_finder.h)
    const InstancePath& model_path(Context& context);
    // The parasitic line of an included DSPF on line `line` (from 0) of
    // `file`, which the parser read without it: the name of its element and
    // where the name starts on the line. False for none.
    bool parasitic_at(std::uint32_t file, std::uint32_t line, std::string& name,
                      std::size_t& column) const;
    // The `.connect` joins of the cell `cell`
    const ConnectJoins& joins(std::uint32_t cell);
    // The `.global` nets of the netlist of `level`
    const GlobalNets& globals(std::uint32_t level);

  private:
    // The query session on the deck's own Netlist, whose readers the
    // lookups share with its answers
    const query::Session& session() const { return *deck_.session(); }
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
    std::unordered_map<std::size_t, GlobalNets> globals_; // by netlist
    std::unordered_map<std::uint32_t, Contexts> contexts_;
    // By file: the definitions in the order of their names
    std::vector<std::vector<std::uint32_t>> defs_by_file_;
    std::vector<std::vector<SiteRun>> sites_by_cell_; // by level
    std::unordered_map<std::uint32_t, ConnectJoins> joins_;
    std::vector<std::pair<std::pair<std::size_t, std::size_t>, std::unique_ptr<Run>>> runs_;
    // By netlist, for the `.lib` sections; the session has the one of the deck
};

} // namespace spice::language
