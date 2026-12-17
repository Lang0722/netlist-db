// The load of a deck for the queries: parse with the DSPF supply, build the
// Netlist, find the root.
#include "query/session.h"

#include <filesystem>
#include <system_error>
#include <utility>

#include "dspf/read.h"
#include "elab/instance_nets.h"
#include "hier/roots.h"
#include "query/diagnostics.h"
#include "query/old/load.h"
#include "query/written.h"
#include "spice/models.h"

namespace spice::query {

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

// `kept`: a copy of each text that `options.texts` gave
bool parse(const LoadOptions& options, const std::vector<string>& sections,
           dspf::IncludedReads& reads, Deck& deck,
           std::unordered_map<string, SuppliedText>& kept, LoadError& error) {
    const string shown = "\"" + options.path + "\"";
    std::error_code not_found; // the parser reports a missing file
    if (fs::is_directory(options.path, not_found)) {
        return io_error(error, shown + " is a directory, not a netlist file");
    }
    ParseOptions parse;
    parse.title_line = options.title_line;
    parse.lib_overrides = options.lib_overrides;
    // A `.prot` region is reported, not read.
    parse.skip_prot = true;
    std::mutex keeping;
    parse.supply = [&](const string& path, SuppliedText& supplied) {
        if (reads.supply(path, supplied)) return true;
        if (!options.texts || !options.texts(path, supplied)) return false;
        const std::lock_guard<std::mutex> lock(keeping);
        kept.emplace(path, supplied);
        return true;
    };
    std::vector<TopFile> tops = {{options.path, ""}};
    for (const string& section : sections) tops.push_back({options.path, section});
    deck = parse_deck(tops, parse);
    if (const Diagnostic* failed = top_io_error(deck)) {
        return io_error(error, "cannot read " + shown + ": " + failed->message);
    }
    for (const auto& file : deck.files) {
        if (file->text.size() > UINT32_MAX) {
            return io_error(error,
                            "\"" + file->path + "\" is larger than 4 GiB, which is not supported");
        }
    }
    return true;
}

bool skips_protected(const Scope& scope) {
    if (!scope.protected_regions.empty()) return true;
    for (const Subckt& def : scope.subckts) {
        if (skips_protected(def.body)) return true;
    }
    return false;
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
    std::shared_ptr<Parsed> parsed = parse(options, {}, error);
    if (parsed == nullptr) return nullptr;
    return of_parse(std::move(parsed), options, error);
}

std::shared_ptr<Parsed> Session::parse(const LoadOptions& options,
                                       const std::vector<std::string>& sections,
                                       LoadError& error) {
    auto parsed = std::make_shared<Parsed>();
    dspf::IncludedReads reads;
    if (!spice::query::parse(options, sections, reads, parsed->deck, parsed->supplied, error)) {
        return nullptr;
    }
    parsed->netlist = build_netlist(parsed->deck, 0);
    parsed->dspf_reads = reads.take();
    return parsed;
}

std::unique_ptr<Session> Session::of_parse(std::shared_ptr<const Parsed> parsed,
                                           const LoadOptions& options, LoadError& error) {
    std::unique_ptr<Session> session(new Session);
    session->options_ = options;
    // The caller's supply is not asked after the load
    session->options_.texts = nullptr;
    session->parsed_ = std::move(parsed);
    const Netlist& netlist = session->netlist();
    if (options.has_top) {
        if (!find_root(netlist, options, session->root_, error)) return nullptr;
        session->root_kind_ = RootKind::Subckt;
    } else {
        session->root_kind_ = is_library(netlist.top) ? RootKind::None : RootKind::TopLevel;
    }
    session->top_ = std::make_unique<TopLevel>(top_level(netlist));
    session->order_ = std::make_unique<InstanceOrder>(netlist, session->top_->scope.parhier());
    if (session->order_->any()) session->top_->scope.set_creation_order(session->order_.get());

    const std::vector<std::pair<string, dspf::IncludedRead>>& reads = session->parsed_->dspf_reads;
    for (const auto& file : session->deck().files) {
        for (const auto& read : reads) {
            if (file->section.empty() && file->path == read.first) {
                session->dspf_lines_.emplace(file.get(), read.second.lines);
            }
        }
    }
    session->dspf_ = std::make_unique<dspf::DspfFiles>(netlist, *session->top_, session->root_,
                                                       reads);
    session->readers_ = std::make_unique<Readers>(netlist, *session->top_, *session->dspf_);
    for (const auto& file : session->deck().files) {
        session->has_protected_ = session->has_protected_ || skips_protected(file->root);
    }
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
        written_nodes(line, nodes);
        for (std::string_view node : nodes) {
            if (node.find('.') != std::string_view::npos) names.add(node);
        }
    };
    for_each_written(level, &Level::elements, &BlockPlace::elements, read);
    return names;
}

const HierFacts& Session::facts() const {
    std::call_once(facts_once_, [&] { facts_ = hierarchy_facts(netlist(), root_); });
    return facts_;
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

const old::Database* Session::old_database(LoadError& error) const {
    std::call_once(old_once_, [&] {
        old::LoadOptions asked;
        asked.path = options_.path;
        asked.has_top = options_.has_top;
        asked.top = options_.top;
        asked.lib_overrides = options_.lib_overrides;
        asked.title_line = options_.title_line;
        asked.texts = [this](const string& path, SuppliedText& supplied) {
            auto kept = parsed_->supplied.find(path);
            if (kept == parsed_->supplied.end()) return false;
            supplied = kept->second;
            return true;
        };
        old::LoadError why;
        auto db = std::make_unique<old::Database>();
        if (old::load(asked, *db, why)) {
            old_ = std::move(db);
        } else {
            old_error_.kind = why.kind == old::LoadError::Kind::Io ? LoadError::Kind::Io
                                                                   : LoadError::Kind::NoTopLevel;
            old_error_.message = std::move(why.message);
        }
    });
    if (old_ == nullptr) error = old_error_;
    return old_.get();
}

} // namespace spice::query
