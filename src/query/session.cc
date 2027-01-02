// The load of a deck for the queries: parse with the DSPF files read in their
// own way, build the Netlists, find the root.
#include "query/session.h"

#include <filesystem>
#include <system_error>
#include <utility>

#include "deck/same_deck.h"
#include "dspf/read.h"
#include "elab/elaborator.h"
#include "hier/roots.h"
#include "netlist/complete.h"
#include "netlist/level_nets.h"
#include "query/diagnostics.h"
#include "query/signals.h"
#include "query/written.h"

namespace spice::query {

const std::vector<SameName>& Readers::same_names_of(const PathLevel& level) {
    std::vector<const Level*> key = {level.level};
    key.insert(key.end(), level.branches->begin(), level.branches->end());
    const auto [known, is_new] = same_names_.try_emplace(std::move(key));
    if (is_new) known->second = same_names(elements_of(level));
    return known->second;
}

namespace {

namespace fs = std::filesystem;
using std::string;

bool io_error(LoadError& error, string message) {
    error.kind = LoadError::Kind::Io;
    error.message = std::move(message);
    return false;
}

// An unreadable top file gives one Io error with no place.
const Diagnostic* top_io_error(const Deck& deck) {
    for (const Diagnostic& d : deck.files[deck.top_files[0]]->root.diagnostics) {
        if (d.kind == DiagnosticKind::Io && !d.pos.is_set()) return &d;
    }
    return nullptr;
}

// The top files of a deck
std::vector<TopFile> tops_of(const LoadOptions& options) {
    std::vector<TopFile> tops = {{options.path, ""}};
    for (const string& file : options.more) tops.push_back({file, ""});
    for (const string& section : options.sections) tops.push_back({options.path, section});
    return tops;
}

// How the parser reads them, for as long as `options` is there
ParseOptions parse_options(const LoadOptions& options) {
    ParseOptions parse;
    parse.title_line = options.title_line;
    parse.lib_overrides = options.lib_overrides;
    parse.reader = dspf::read_for_parser;
    if (options.texts) {
        parse.supply = [&](const string& path, SuppliedText& supplied) {
            return options.texts(path, supplied) && !dspf::is_dspf_file(path);
        };
    }
    parse.stand_ins = options.stand_ins;
    if (options.before != nullptr) parse.before = &options.before->deck;
    return parse;
}

bool read_deck(const LoadOptions& options, Deck& deck, LoadError& error) {
    const string shown = "\"" + options.path + "\"";
    std::error_code not_found; // the parser reports a missing file
    if (fs::is_directory(options.path, not_found)) {
        return io_error(error, shown + " is a directory, not a netlist file");
    }
    deck = parse_top_files(tops_of(options), parse_options(options));
    if (const Diagnostic* failed = top_io_error(deck)) {
        return io_error(error, failed->message);
    }
    for (const auto& file : deck.files) {
        if (file->text.size() > UINT32_MAX) {
            return io_error(error,
                            "\"" + file->path + "\" is larger than 4 GiB, which is not supported");
        }
    }
    return true;
}

// Parsed::netlists
std::vector<std::shared_ptr<const Netlist>> netlists_of(const Deck& deck) {
    std::vector<std::shared_ptr<const Netlist>> sections;
    std::vector<Netlist> more;
    for (std::size_t top = 1; top < deck.top_files.size(); ++top) {
        Netlist netlist = build_netlist(deck, top);
        if (deck.files[deck.top_files[top]]->section.empty()) {
            more.push_back(std::move(netlist));
        } else {
            sections.push_back(std::make_shared<const Netlist>(std::move(netlist)));
        }
    }
    auto netlist = std::make_shared<Netlist>(build_netlist(deck, 0));
    complete(*netlist, std::move(more));
    std::vector<std::shared_ptr<const Netlist>> all{std::move(netlist)};
    all.insert(all.end(), sections.begin(), sections.end());
    return all;
}

bool find_root(const Netlist& netlist, const LoadOptions& options, const SubcktDef*& root,
               LoadError& error) {
    FoundDefinition found = find_definition(netlist, options.top);
    error.kind = LoadError::Kind::NoTopLevel;
    switch (found.result) {
    case FoundDefinition::Result::Found: root = found.def; return true;
    case FoundDefinition::Result::Ambiguous: {
        string names;
        for (const string& name : found.names) names += (names.empty() ? "" : ", ") + name;
        error.message = "`" + options.top + "` names " + std::to_string(found.names.size()) +
                        " nested definitions (" + names + "): pass the qualified name";
        return false;
    }
    case FoundDefinition::Result::NotFound: break;
    }
    error.message = "no subckt named `" + options.top + "` (from `top`)";
    return false;
}

} // namespace

std::unique_ptr<Session> Session::load(const LoadOptions& options, LoadError& error) {
    std::shared_ptr<const Parsed> parsed = parse(options, error);
    if (parsed == nullptr) return nullptr;
    return of_parse(std::move(parsed), options, error);
}

std::shared_ptr<const Parsed> Session::parse(const LoadOptions& options, LoadError& error) {
    auto parsed = std::make_shared<Parsed>();
    if (!read_deck(options, parsed->deck, error)) return nullptr;
    const Parsed* before = options.before.get();
    const bool is_same =
        before != nullptr && spice::changed(before->deck, parsed->deck) == Changed::No;
    parsed->netlists = is_same ? before->netlists : netlists_of(parsed->deck);
    return parsed;
}

Changed Session::changed(const LoadOptions& options) {
    return spice::changed(tops_of(options), parse_options(options));
}

std::unique_ptr<Session> Session::of_parse(std::shared_ptr<const Parsed> parsed,
                                           const LoadOptions& options, LoadError& error) {
    const Netlist& netlist = *parsed->netlists.front();
    Root root;
    RootKind kind = is_library(netlist.top) ? RootKind::None : RootKind::TopLevel;
    if (options.has_top) {
        if (!find_root(netlist, options, root.def, error)) return nullptr;
        kind = RootKind::Subckt;
    }
    return made(std::move(parsed), options, kind, std::move(root));
}

std::unique_ptr<Session> Session::rooted_at(Root root) const {
    const RootKind kind = root.def == nullptr ? RootKind::TopLevel : RootKind::Subckt;
    return made(parsed_, options_, kind, std::move(root));
}

std::unique_ptr<Session> Session::made(std::shared_ptr<const Parsed> parsed,
                                       const LoadOptions& options, RootKind kind, Root root) {
    std::unique_ptr<Session> session(new Session);
    session->options_ = options;
    // The caller's texts are not asked after the load, and an earlier parse is
    // let go
    session->options_.texts = nullptr;
    session->options_.before = nullptr;
    session->parsed_ = std::move(parsed);
    session->root_kind_ = kind;
    session->root_ = std::move(root);
    const Netlist& netlist = session->netlist();
    session->top_ = std::make_unique<TopLevel>(top_level(netlist));
    session->order_ = std::make_unique<InstanceOrder>(netlist, session->top_->scope.parhier());
    if (session->order_->any()) session->top_->scope.set_creation_order(session->order_.get());

    const Deck& deck = session->deck();
    for (const dspf::IncludedFile& dspf : dspf::included_files(deck)) {
        session->dspf_lines_.emplace(dspf.file, dspf.read->lines);
    }
    session->dspf_ =
        std::make_unique<dspf::DspfFiles>(deck, netlist, *session->top_, session->root());
    session->readers_ = std::make_unique<Readers>(netlist, *session->top_, *session->dspf_);
    return session;
}

Session::~Session() = default;

const NameSet& Session::dotted_nodes(const Level& level) const {
    std::lock_guard<std::mutex> hold(names_lock_);
    const auto known = dotted_nodes_.find(&level);
    if (known != dotted_nodes_.end()) return known->second;
    NameSet& names = dotted_nodes_[&level];
    std::vector<std::string_view> nodes;
    auto read = [&](const ElementLine& line, bool) {
        nodes.clear();
        line_nodes(line, nodes);
        if (line.kind() == RecordKind::Mosfet) {
            // which of its other words are nodes depends on the instance
            const Mosfet& mos = line.mosfet();
            for (Span node : mos.extra_nodes) nodes.push_back(line.text(node));
            if (mos.model.is_set()) nodes.push_back(line.text(mos.model));
        }
        for (std::string_view node : nodes) {
            if (node.find('.') != std::string_view::npos) names.add(without_escapes(node));
        }
    };
    for_each_written(level, &Level::elements, &BlockPlace::elements, read);
    return names;
}

const Circuit& Session::circuit() const {
    std::call_once(circuit_once_, [&] {
        ElabOptions options;
        options.unreached = true;
        options.globals.assign(root_.globals.begin(), root_.globals.end());
        elaborate_from(netlist(), root(), options, circuit_);
    });
    return circuit_;
}

Signals& Session::signals() const {
    if (signals_ == nullptr) signals_ = std::make_unique<Signals>(*this);
    return *signals_;
}

Signals& Session::nets() const {
    if (nets_ != nullptr) return *nets_;
    if (!signal::has_zero_source(circuit())) return signals();
    nets_ = std::make_unique<Signals>(*this, false);
    return *nets_;
}

const HierFacts& Session::facts() const {
    std::call_once(facts_once_, [&] { facts_ = hierarchy_facts(netlist(), circuit()); });
    return facts_;
}

const AnalysisPlans& Session::analyses() const {
    // (on a top level of its own, as another thread can ask `top_` for a value at this time)
    std::call_once(analyses_once_,
                   [&] { analyses_ = analysis_plans(netlist(), top_level(netlist())); });
    return analyses_;
}

const OutputPlans& Session::outputs() const {
    std::call_once(outputs_once_,
                   [&] { outputs_ = output_plans(netlist(), top_level(netlist()), circuit()); });
    return outputs_;
}

void Session::bind_lines() const {
    const HierFacts& hier = facts();
    auto add = [&](const Level& level) {
        for (const ElementLine* line : written_elements(level)) {
            const HierFacts::XLine* x = hier.x_line(line);
            if (x == nullptr) continue;
            for (const HierFacts::Binding& binding : x->bindings) {
                XLines& lines = binding.def != nullptr
                                    ? bound_[binding.def]
                                    : unbound_[subckt_key(line->text(line->subckt_call().subckt))];
                lines.push_back(x);
            }
        }
    };
    add(netlist().top);
    for (const SubcktDef* parent : all_definitions(netlist())) add(parent->body);
}

const std::vector<const HierFacts::XLine*>& Session::bound_lines(const SubcktDef& def) const {
    std::call_once(bound_once_, [&] { bind_lines(); });
    static const XLines none;
    const auto found = bound_.find(&def);
    return found == bound_.end() ? none : found->second;
}

const std::vector<const HierFacts::XLine*>& Session::unbound_lines(std::string_view name) const {
    std::call_once(bound_once_, [&] { bind_lines(); });
    static const XLines none;
    const auto found = unbound_.find(subckt_key(trim(name)));
    return found == unbound_.end() ? none : found->second;
}

const std::vector<Diag>& Session::diagnostics() const {
    std::call_once(diagnostics_once_, [&] { diagnostics_ = load_diagnostics(*this); });
    return diagnostics_;
}

Loc Session::loc(const SourceFile* file, std::uint32_t line) const {
    Loc at;
    if (file == nullptr) return at;
    at.file = file->path;
    auto lines = dspf_lines_.find(file);
    at.line = lines == dspf_lines_.end() ? line : lines->second.file_line(line);
    return at;
}

} // namespace spice::query
