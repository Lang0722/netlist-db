// The lowering: one walk of the parse tree, in deck order, that fills the
// model of the queries (model.h). It follows includes in place, so a file
// included twice is read twice (golden `inc_twice_param_only`), with its
// diagnostics on the first read only. Every branch of `.if` blocks and every
// `.alter` block is visited.
//
// The walk order is part of the answers: a name is shown as first spelled,
// which is the first spelling interned. So each statement interns its names
// in a fixed order (element line: pins, model, parameters, then the name).
//
// X lines keep only the callee name: HSPICE binds them along the instance
// path, so a query does it.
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
#include "query/old/load.h"
#include "query/old/model.h"
#include "query/old/text.h"
#include "spice/tree.h"

namespace spice::query::old {

// Where the statements being lowered are
struct Place {
    std::uint32_t file = 0; // in `Database::files`
    DefId def = kRoot;
    std::size_t depth = 0; // the `.subckt` bodies around them
    bool report = true;    // false on a later read of the file
};

// "No read": the statements of the top file
constexpr std::uint32_t kTopFile = UINT32_MAX;

// One read of an included file
struct IncludeSite {
    LocIdx line;                    // the include line
    std::uint32_t outer = kTopFile; // the read that holds that line
};

// The conditions of the open `.if` blocks of one level, outermost first, for
// the `.connect` statements of the branch being read: a query decides later
// which branch HSPICE takes.
struct IfChain {
    std::vector<IfCondition> conditions;
    std::vector<std::size_t> starts; // where each open block starts in `conditions`
    // In `Database::if_branches`, once a statement of the branch has one
    std::uint32_t branch = ConnectDef::kNoBranch;

    void open(std::string condition);       // an `.if` line
    void next_condition(std::string text);  // an `.elseif` line
    void last_branch();                     // an `.else` line
    void close();                           // an `.endif` line
};

// What the lines of a MOSFET depend on, read before the walk (prepass.cc)
struct MosPrepass {
    // Lower case: the NMOS and PMOS cards of the first run, and the base
    // `nch` of each bin `nch.1`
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
    // Moves the texts of the files of `deck` into `db`
    Lowering(Deck& deck, Database& db);

    // False, with `error`, only for a bad `options.top`
    bool run(const LoadOptions& options, LoadError& error);

    std::size_t protected_regions() const { return protected_regions_; }
    // By file: the definitions its top-level lines went to, one per read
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
    // When `a` and `b` are one line read twice (by the reads `a_site` and
    // `b_site`): the include lines that read the file, in words. Else empty.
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
    // `start_element`, then pins, model and parameters, then `finish_element`
    Element start_element(ElemKind kind, Span name, const Place& at);
    static constexpr std::size_t kNoNodesEnd = SIZE_MAX;
    // `rcl_nodes_end`: for an R, C or L line, the byte after its second node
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
    // Maps a line of the text to a line of the file: every place is made here,
    // so a text that left lines out (an included DSPF) names its file's lines.
    LocIdx loc(std::uint32_t file, std::uint32_t line) const {
        return {file, db_.files[file].lines.file_line(line)};
    }
    LocIdx loc(const Place& at, std::uint32_t line) const { return loc(at.file, line); }
    std::string loc_text(LocIdx loc) const;
    void report(Level level, const char* code, std::string message);
    void report(Level level, const char* code, std::string message, LocIdx loc);
    ParamDef key_value(const KeyValue& param, const Place& at);
    // For a number, the text at `from` (when `has_from`) is kept only when it
    // reads as the same number.
    ParamDef value_param(Sym name, const Value& value, std::uint32_t line, bool has_from,
                         std::size_t from, const Place& at);

    Deck& deck_;
    Database& db_;

    std::vector<bool> visited_;          // by file: its diagnostics were reported
    std::vector<std::uint32_t> reading_; // the files being read, the top file first
    IncludeLimits limits_;
    std::vector<std::vector<DefId>> file_defs_; // see `file_defs`
    std::vector<IncludeSite> sites_;
    std::uint32_t site_ = kTopFile;         // the read of the file being lowered
    std::vector<std::uint32_t> def_sites_;  // by definition: the read that gave it

    // The first `.model` card of each name of the first run, by `def_key`
    struct FirstCard {
        LocIdx loc;
        std::uint32_t site = kTopFile;
    };
    std::unordered_map<std::uint64_t, FirstCard> first_cards_;
    std::unordered_set<std::uint32_t> globals_seen_; // the names of `Database::globals`
    LineMemo error_line_;                            // the line of the last diagnostic
    MosPrepass mos_;
    // Warnings given once per file, also when read for two `.lib` sections
    std::unordered_set<std::string> warned_non_utf8_;
    std::unordered_set<std::string> warned_lone_cr_;
    std::uint32_t alter_ = 0;         // the `.alter` block being lowered
    std::vector<LocIdx> alter_errors_; // `.alter` lines reported as inside a `.subckt`
    std::uint32_t open_ifs_ = 0; // in the level being lowered (a `.subckt` body has its own)
    IfChain ifs_;
    std::vector<AnalysisCount> analysis_counts_;
    std::vector<DataBlock> data_blocks_;
    std::vector<Sweep> sweeps_; // each one once: a file included twice is read twice
    // The last value of each bin option read so far (see `BinOptions`)
    struct BinOptionsRead {
        bool has_number[4] = {false, false, false, false}; // scale, scalm, defl, defw
        double number[4] = {0, 0, 0, 0};
        bool has_wnflag = false;
        bool wnflag = true;
    } bins_;
    std::size_t protected_regions_ = 0;
};

} // namespace spice::query::old
