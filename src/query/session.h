// A loaded deck for the queries: the parse, the Netlist, its top level, the
// root of the instance paths, the DSPF files, and what the answers compute
// on first use (the circuit, the facts and the diagnostics read from it).
// Queries never change what a load holds, so threads can share a session.
#pragma once

#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "deck/file_stamp.h"
#include "dspf/files.h"
#include "elab/analysis_plans.h"
#include "elab/card_finder.h"
#include "elab/facts.h"
#include "elab/output_plans.h"
#include "hier/order.h"
#include "hier/path.h"
#include "models/instance_nodes.h"
#include "models/selector.h"
#include "query/answers.h"
#include "spice/circuit.h"
#include "spice/levels.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "text/line_map.h"
#include "text/name_set.h"

namespace spice::query {

struct Parsed;

struct LoadOptions {
    std::string path; // the top file of the deck
    // Files with cells and models that the netlist uses and does not have
    // (netlist/complete.h)
    std::vector<std::string> more;
    // `.lib` sections of the top file that are read beside it, each as a
    // netlist of its own
    std::vector<std::string> sections;
    // The root definition for a deck of definitions alone, as
    // `find_definition` (hier/roots.h) reads it: `cell`, `outer>cell`
    bool has_top = false;
    std::string top;
    std::vector<LibOverride> lib_overrides; // another corner
    TitleLine title_line = TitleLine::Auto; // how line 1 of the top file is read
    // Texts in place of files (an editor's open documents); empty: read the
    // disk. `.lib` sections and included DSPF files are read from the disk.
    // Asked during `Session::parse` only.
    SupplyText texts;
    // Files that are read in place of others, `.lib` files too: the deck as it
    // was or as it could be. `texts` is asked before them.
    std::vector<StandIn> stand_ins;
    // An earlier parse of this netlist, or of another one with files of it:
    // what is the same in both is taken from it (ParseOptions::before), and the
    // result is the one of a parse without it. Used during `Session::parse`
    // only.
    std::shared_ptr<const Parsed> before;
    // The names in the answers about signals (signals.h) as they are written, and not in lower
    // case: for a program that shows the netlist as its designer wrote it
    bool as_written = false;
};

// Another root for the instance paths of a parse
struct Root {
    const SubcktDef* def = nullptr; // one of its definitions; null: the top level
    // What the answers about signals put before a path from there: `TOP` for `TOP.X1.n`
    std::string name;
    std::vector<std::string> globals; // ElabOptions::globals
};

struct LoadError {
    enum class Kind {
        Io,         // the top file cannot be read
        NoTopLevel, // `LoadOptions::top` names no definition, or several
    };
    Kind kind = Kind::Io;
    std::string message;
};

// The level of a diagnostic
enum class DiagLevel { Error, Warning, Info };

// One diagnostic of the load
struct Diag {
    DiagLevel level = DiagLevel::Error;
    std::string code; // `syntax_error`, ...
    std::string message;
    bool has_loc = false;
    Loc loc;
};

// A parse that sessions share: the deck, and the Netlists that are made of it
// alone. The first is that of the top file, with what it lacks from the files
// of LoadOptions::more; the others are those of LoadOptions::sections, in order.
struct Parsed {
    Deck deck;
    std::vector<std::shared_ptr<const Netlist>> netlists; // the first is always there
};

// The readers of the engine that keep what they read: the answers about
// instance paths use them, one thread at a time (Session::with_readers).
struct Readers {
    Readers(const Netlist& netlist, const TopLevel& top, dspf::DspfFiles& files)
        : dspf(files), paths(netlist, top), models(netlist.top, top.active.branches) {}

    dspf::DspfFiles& dspf;
    PathFinder paths;
    Selector models;
    // The lines of one name in an instance, `level` of a path
    const std::vector<SameName>& same_names_of(const PathLevel& level);

  private:
    // By the level and its active branches
    std::map<std::vector<const Level*>, std::vector<SameName>> same_names_;
};

// What the root of the instance paths is
enum class RootKind {
    TopLevel, // the top level has element lines
    Subckt,   // the definition `LoadOptions::top` names
    None,     // a deck of definitions alone
};

class Signals; // signals.h

class Session {
  public:
    // Null with `error` when the top file cannot be read, or `top` names no
    // definition. Every other problem is a diagnostic.
    static std::unique_ptr<Session> load(const LoadOptions& options, LoadError& error);
    // The parse of `load`
    static std::shared_ptr<const Parsed> parse(const LoadOptions& options, LoadError& error);
    // Whether it would find something else now than LoadOptions::before: `changed` of
    // deck/same_deck.h
    static Changed changed(const LoadOptions& options);
    // A session on a parse of `options.path`, rooted as `options` says
    static std::unique_ptr<Session> of_parse(std::shared_ptr<const Parsed> parsed,
                                             const LoadOptions& options, LoadError& error);
    // A session on the parse of this one, with another root
    std::unique_ptr<Session> rooted_at(Root root) const;
    ~Session();

    // (without `texts` and `before`, which only a parse uses)
    const LoadOptions& options() const { return options_; }
    const std::shared_ptr<const Parsed>& parsed() const { return parsed_; }
    const Deck& deck() const { return parsed_->deck; }
    const Netlist& netlist() const { return *parsed_->netlists.front(); }
    const TopLevel& top() const { return *top_; }
    RootKind root_kind() const { return root_kind_; }
    // Null: the top level
    const SubcktDef* root() const { return root_.def; }
    const std::string& root_name() const { return root_.name; }

    // The order HSPICE creates the instances in, for `.param` functions
    const InstanceOrder& order() const { return *order_; }

    // The circuit from the root, with the cells of the subckts that the root
    // does not reach (ElabOptions::unreached)
    const Circuit& circuit() const;
    // The facts of the hierarchy, read from it
    const HierFacts& facts() const;
    // What the analysis lines of the first run do
    const AnalysisPlans& analyses() const;
    // What its output lines and its measures read
    const OutputPlans& outputs() const;
    // Every diagnostic, in the order of `diagnostics.h`
    const std::vector<Diag>& diagnostics() const;
    // Of the files that the parser read without some of their lines
    const std::unordered_map<const SourceFile*, LineMap>& line_maps() const { return dspf_lines_; }

    // The X lines that bind to `def` on the paths from the root, or where an
    // unreached definition is written: the top level's, then those of each
    // definition in the order of `all_definitions`, each in netlist order
    const std::vector<const HierFacts::XLine*>& bound_lines(const SubcktDef& def) const;
    // The X lines that call `name` and have no definition to bind to on some
    // path (or where an unreached definition is written), in the same order
    const std::vector<const HierFacts::XLine*>& unbound_lines(std::string_view name) const;

    // `use(files)` with the DSPF files, which read on first use: one thread
    // at a time.
    template <class Use>
    auto with_dspf(Use use) const {
        std::lock_guard<std::mutex> hold(lock_);
        return use(*dspf_);
    }
    // `use(readers)`: one thread at a time, as the instances that a reader
    // makes share what the levels of the session compute.
    template <class Use>
    auto with_readers(Use use) const {
        std::lock_guard<std::mutex> hold(lock_);
        return use(*readers_);
    }

    // `use(signals)`: one thread at a time. They are made at the first call. (`use` can call
    // `with_readers`, and nothing in there can call this.)
    template <class Use>
    auto with_signals(Use use) const {
        std::lock_guard<std::mutex> hold(signals_lock_);
        return use(signals());
    }
    // The same with the nets as they are written: a source of 0 V is a device between two of them,
    // and does not make them one. (Without such a source they are the ones of `with_signals`.)
    template <class Use>
    auto with_nets(Use use) const {
        std::lock_guard<std::mutex> hold(signals_lock_);
        return use(nets());
    }

    // The words of the element lines of `level` as written (written.h) that
    // can be nodes and hold a `.`, read on first use: a full node name can
    // name them
    const NameSet& dotted_nodes(const Level& level) const;

    // The file and line of the file of a line of the parse: an included DSPF
    // was parsed without its parasitic lines.
    Loc loc(const SourceFile* file, std::uint32_t line) const;

  private:
    Session() = default;
    static std::unique_ptr<Session> made(std::shared_ptr<const Parsed> parsed,
                                         const LoadOptions& options, RootKind kind, Root root);
    Signals& signals() const;
    Signals& nets() const;

    LoadOptions options_;
    std::shared_ptr<const Parsed> parsed_;
    // The creation order of the instances, as the hierarchy walk gives it to
    // the scopes below the top level (before `top_`, which uses it)
    std::unique_ptr<InstanceOrder> order_;
    std::unique_ptr<TopLevel> top_;
    RootKind root_kind_ = RootKind::None;
    Root root_;
    std::unique_ptr<dspf::DspfFiles> dspf_;
    std::unique_ptr<Readers> readers_;
    // For `dspf_` and `readers_`
    mutable std::mutex lock_;
    mutable std::mutex signals_lock_;
    mutable std::unique_ptr<Signals> signals_, nets_;
    mutable std::mutex names_lock_;
    mutable std::unordered_map<const Level*, NameSet> dotted_nodes_;
    // The files the parser read without their parasitic lines
    std::unordered_map<const SourceFile*, LineMap> dspf_lines_;

    mutable std::once_flag circuit_once_;
    mutable Circuit circuit_;
    mutable std::once_flag facts_once_;
    mutable HierFacts facts_;
    mutable std::once_flag analyses_once_;
    mutable AnalysisPlans analyses_;
    mutable std::once_flag outputs_once_;
    mutable OutputPlans outputs_;
    mutable std::once_flag diagnostics_once_;
    mutable std::vector<Diag> diagnostics_;
    mutable std::once_flag bound_once_;
    using XLines = std::vector<const HierFacts::XLine*>;
    void bind_lines() const; // makes the two
    mutable std::unordered_map<const SubcktDef*, XLines> bound_;
    mutable std::unordered_map<std::string, XLines> unbound_; // by `subckt_key`
};

} // namespace spice::query
