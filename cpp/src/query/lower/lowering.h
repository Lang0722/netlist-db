// The lowering: one walk of the parse tree, in the order of the deck, that
// fills the model of the queries (model.h).
//
// The walk follows an include line into the file that it names, so the
// statements of a file included inside a `.subckt` belong to that
// definition, and a file included twice is read twice, as HSPICE reads
// it (its diagnostics are reported on the first read only). Every
// statement is visited once for each place where it stands, on all the
// branches of `.if` blocks and in all `.alter` blocks.
//
// The order of the walk is a part of the answers: a name is shown as it
// is first spelled in the deck, and the first spelling is the first one
// that this walk interns. So each function here interns the names of its
// statement in a fixed order (for an element line: the pins, the model,
// the parameters, and the name of the element last).
//
// X lines are not bound to definitions here: HSPICE binds them along the
// instance path, so that is the work of a query. Only the name is kept.
//
// The class is in several files: walk.cc (the walk, `.subckt`, `.param`,
// `.if`, `.alter`), include.cc, diagnose.cc (the diagnostics of the
// parser, in the words of the queries), statements.cc (`.model`,
// `.option`, `.connect`, the commands), sweeps.cc, elements.cc (the
// element lines) and element_values.cc (their parameters).
#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "deck/include_limits.h"
#include "query/load.h"
#include "query/model.h"
#include "query/text.h"
#include "spice/tree.h"

namespace spice::query {

// Where the statements being lowered are
struct Place {
    std::uint32_t file = 0; // their file: an index in `Database::files`
    DefId def = kRoot;      // the definition that they go to
    std::size_t depth = 0;  // the `.subckt` bodies around them
    // False on a later visit of the file: its diagnostics are reported
    // once.
    bool report = true;
};

// "No read": the statements of the top file
constexpr std::uint32_t kTopFile = UINT32_MAX;

// One read of an included file
struct IncludeSite {
    LocIdx line;                    // the include line
    std::uint32_t outer = kTopFile; // the read that holds that line
};

// The conditions of the branches of the `.if` blocks that are open in one
// level, the outermost block first, for the `.connect` statements of the
// branch being read. The queries read every branch, so the conditions are
// kept to decide later which branch HSPICE takes.
struct IfChain {
    std::vector<IfCondition> conditions;
    std::vector<std::size_t> starts; // where each open block starts in `conditions`
    // The index in `Database::if_branches` of the branch being read, once
    // a statement of it has one
    std::uint32_t branch = ConnectDef::kNoBranch;

    void open(std::string condition);       // an `.if` line
    void next_condition(std::string text);  // an `.elseif` line
    void last_branch();                     // an `.else` line
    void close();                           // an `.endif` line
};

// What the lines of a MOSFET depend on, read before the walk (prepass.cc)
struct MosPrepass {
    // The names, in lower case, of the NMOS and PMOS cards of the first
    // run, and the base `nch` of each bin `nch.1`
    std::unordered_set<std::string> models;
    bool wl = false; // `.option wl`: the first value after the model is W
};
MosPrepass read_mos_prepass(const Deck& deck, const std::vector<File>& files);

// One sweep of an analysis line
struct Sweep {
    Sym name;
    bool data_block = false; // the name is that of a `.data` block (`data=d1`)
    const char* command = ""; // `dc`, `tran`, `ac` or `noise`
    LocIdx loc;               // the analysis line
};

// A `.data` block of the first run
struct DataBlock {
    Sym name;
    std::vector<Sym> params;
    LocIdx loc;
};

// An analysis or output command (`tran`, `print`, ...), counted over its
// reported lines: it gets one diagnostic, at its first line.
struct AnalysisCount {
    std::string_view command;
    std::size_t count = 0;
    LocIdx loc;         // the first line
    std::size_t at = 0; // the diagnostics of the load before that line
};

class Lowering {
  public:
    // Takes the texts of the files of `deck` into `db`.
    Lowering(Deck& deck, Database& db);

    // Fills the database. False, with `error`, only for a bad
    // `options.top`.
    bool run(const LoadOptions& options, LoadError& error);

    // The number of `.prot` regions that were reported
    std::size_t protected_regions() const { return protected_regions_; }
    // By file: the definitions that its top-level lines were lowered into
    // (one for each place that includes it)
    const std::vector<std::vector<DefId>>& file_defs() const { return file_defs_; }

  private:
    // ----------------------------------------------------------- walk.cc
    void start_root(std::uint32_t top);
    void report_after_end(std::uint32_t top);
    void report_unused_overrides(const LoadOptions& options);
    bool choose_root(const LoadOptions& options, LoadError& error);
    void scope(const Scope& scope, const Place& at);
    void statements(const Scope& scope, std::size_t first, std::size_t last,
                    std::size_t first_diagnostic, std::size_t last_diagnostic, const Place& at);
    void statement(const Scope& scope, Record record, const Place& at);
    void skipped_elements(const Scope& scope, std::size_t first, std::size_t last,
                          const Place& at);
    void non_utf8(std::uint32_t file);
    void alter_block(const Alter& line, const Place& at);
    void alter_in_subckt(const Alter& line, const Place& at);
    void cond_line(const CondLine& line, const Place& at);
    void protected_region(const ProtectedRegion& region, const Place& at);
    void end_in_include(std::uint32_t line, const Place& at);
    void subckt(const Subckt& subckt, const Place& at);
    void duplicate_subckt(DefId duplicate, DefId first, DefId parent);
    void param(const KeyValue& param, const Place& at);
    void global(Span name, const Place& at);

    // -------------------------------------------------------- include.cc
    void include(const Include& line, const Place& at);
    void read_included(std::uint32_t file, const Include& line, const Place& at);
    void include_cycle(std::uint32_t again, const Include& line, const Place& at);
    // When the statements at `a` and `b` are one line read twice (by the
    // reads `a_site` and `b_site` of its file): the include lines that
    // read the file, in words. Else an empty text.
    std::string read_twice(LocIdx a, LocIdx b, std::uint32_t a_site, std::uint32_t b_site) const;
    // `read_twice`, or where the first of the two is
    std::string twice_or_first(LocIdx first, LocIdx second, std::uint32_t first_site,
                               std::uint32_t second_site) const;

    // ------------------------------------------------------- diagnose.cc
    void parser_diagnostic(const Diagnostic& diagnostic, const Place& at);
    void include_error(const IncludeResult& result, const Place& at);
    void report_statement(Level level, const char* code, std::string what, Pos pos,
                          const Place& at);
    void quote_check(TextRef text, LocIdx loc);

    // ----------------------------------------------------- statements.cc
    void model(const Model& model, const Place& at);
    void first_card(DefId def, Sym name, LocIdx loc);
    void function(const ParamFunction& function, const Place& at);
    void connect(const Connect& connect, const Place& at);
    void option(const Option& option, const Place& at);
    void parhier(const ParamDef& option, const Place& at);
    void bin_option(const Option& option, const Place& at);
    void command(const Command& command, const Place& at);
    void temp(const Command& command, LocIdx loc, const Place& at);
    void write_analysis_counts();

    // --------------------------------------------------------- sweeps.cc
    void data_blocks(const Scope& scope, std::size_t first, std::size_t last, const Place& at);
    void record_sweeps(const char* command, const Command& line, LocIdx loc, const Place& at);
    std::vector<Swept> swept_names() const;

    // ------------------------------------ elements.cc, element_values.cc
    void element(const Passive& line, ElemKind kind, std::string_view key, const Place& at);
    void element(const Source& line, ElemKind kind, const Place& at);
    void element(const Mosfet& line, const Place& at);
    void element(const Bjt& line, const Place& at);
    void element(const Diode& line, const Place& at);
    void element(const SubcktCall& line, const Place& at);
    void element(const ControlledSource& line, const Place& at);
    void element(const MutualInductor& line, const Place& at);
    void element(const OtherElement& line, const Place& at);
    // An element line is lowered between these two: `start_element`, then
    // its pins, its model and its parameters, then `finish_element`.
    Element start_element(ElemKind kind, Span name, const Place& at);
    static constexpr std::size_t kNoNodesEnd = SIZE_MAX;
    // `rcl_nodes_end`: for an R, C or L line, the byte after its second
    // node.
    void finish_element(Element element, Span name, const Place& at,
                        std::size_t rcl_nodes_end = kNoNodesEnd);
    bool too_many_mos_nodes(const Mosfet& line, const Place& at);
    void pwl_warnings(const Source& line, LocIdx loc, const Place& at);
    void pin(Span node, const Place& at);
    void add_key_value(const KeyValue& param, const Place& at);
    void key_values(const std::vector<KeyValue>& params, const Place& at);
    Sym key_sym(std::string_view key, std::size_t value_at, bool need_equals, const Place& at);
    void positional(std::initializer_list<std::string_view> names,
                    const std::vector<TextValue>& values, const Place& at);
    void positional(std::string_view name, const TextValue& value, const Place& at);
    void token(Sym name, const TextValue& value, const Place& at);
    void rcl_value(const Passive& line, std::string_view key, const Place& at);
    void mosfet_values(const Mosfet& line, const Place& at);
    void source_values(const Source& line, const Place& at);

    // ------------------------------------------------- shared (walk.cc)
    std::string_view text(const Place& at) const { return db_.files[at.file].text; }
    std::string_view text(Span span, const Place& at) const { return text_of(text(at), span); }
    Sym intern(Span span, const Place& at) { return db_.names.intern(text(span, at)); }
    Def& def(const Place& at) { return db_.def(at.def); }
    // The line `line` of the text of the file `file`, as a line of the
    // file: every place that the lowering makes is made here, so a text
    // that left lines out (an included DSPF) names the lines of its file.
    LocIdx loc(std::uint32_t file, std::uint32_t line) const {
        return {file, db_.files[file].lines.file_line(line)};
    }
    LocIdx loc(const Place& at, std::uint32_t line) const { return loc(at.file, line); }
    std::string loc_text(LocIdx loc) const;
    void report(Level level, const char* code, std::string message);
    void report(Level level, const char* code, std::string message, LocIdx loc);
    // The parameter `key=value`
    ParamDef key_value(const KeyValue& param, const Place& at);
    // The parameter `name` with the value `value`, which is written on
    // `line`. For a number, its text is looked for at `from` (when
    // `has_from`) and kept only when it reads as the same number.
    ParamDef value_param(Sym name, const Value& value, std::uint32_t line, bool has_from,
                         std::size_t from, const Place& at);

    Deck& deck_;
    Database& db_;

    // The walk into included files
    std::vector<bool> visited_;          // by file: its diagnostics were reported
    std::vector<std::uint32_t> reading_; // the files being read, the top file first
    IncludeLimits limits_;
    std::vector<std::vector<DefId>> file_defs_; // see `file_defs`
    std::vector<IncludeSite> sites_;        // each read of an included file
    std::uint32_t site_ = kTopFile;         // the read of the file being lowered
    std::vector<std::uint32_t> def_sites_;  // by definition: the read that gave it

    // The first `.model` card of each name of the first run in each
    // scope (by `def_key`): its line, and the read of its file
    struct FirstCard {
        LocIdx loc;
        std::uint32_t site = kTopFile;
    };
    std::unordered_map<std::uint64_t, FirstCard> first_cards_;
    std::unordered_set<std::uint32_t> globals_seen_; // the names of `Database::globals`
    LineMemo error_line_;                            // the line of the last diagnostic
    MosPrepass mos_;
    // The files with a warning that is given once for a file, also when
    // the file is read for two `.lib` sections
    std::unordered_set<std::string> warned_non_utf8_;
    std::unordered_set<std::string> warned_lone_cr_;
    std::uint32_t alter_ = 0;         // the `.alter` block being lowered
    std::vector<LocIdx> alter_errors_; // the `.alter` lines reported as inside a `.subckt`
    // The `.if` blocks that are open in the level being lowered (a
    // `.subckt` body has its own)
    std::uint32_t open_ifs_ = 0;
    IfChain ifs_;
    std::vector<AnalysisCount> analysis_counts_;
    std::vector<DataBlock> data_blocks_;
    std::vector<Sweep> sweeps_; // each one once: a file included twice is read twice
    // The bin options read so far (see `BinOptions`): the last number of
    // each, and the last `wnflag`
    struct BinOptionsRead {
        bool has_number[4] = {false, false, false, false}; // scale, scalm, defl, defw
        double number[4] = {0, 0, 0, 0};
        bool has_wnflag = false;
        bool wnflag = true;
    } bins_;
    std::size_t protected_regions_ = 0;
};

} // namespace spice::query
