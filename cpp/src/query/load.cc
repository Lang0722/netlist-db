#include "query/load.h"

#include <algorithm>
#include <filesystem>
#include <system_error>

#include "deck/paths.h"
#include "query/connect.h"
#include "query/dspf/back_annotated/attach.h"
#include "query/hier/analyze.h"
#include "query/lower/lowering.h"
#include "query/params/cond.h"

namespace spice::query {

namespace {

namespace fs = std::filesystem;
using std::string;

bool io_error(LoadError& error, string message) {
    error.kind = LoadError::Kind::Io;
    error.message = std::move(message);
    return false;
}

// The error of a top file that could not be read: the parser then gives
// one error with no place.
const Diagnostic* top_io_error(const Deck& deck) {
    for (const Diagnostic& d : deck.files[deck.top_files[0]]->root.diagnostics) {
        if (d.kind == DiagnosticKind::Io && !d.pos.is_set()) return &d;
    }
    return nullptr;
}

// The number of distinct files of the deck: those that were read, and
// those that an include line of `deck` names and that could not be read.
// `a/../b.sp` and `b.sp` are one file.
std::size_t distinct_files(const std::vector<File>& files, const Deck& deck) {
    std::vector<string> paths;
    auto add = [&](const string& path) {
        std::error_code not_found;
        fs::path real = fs::canonical(path, not_found);
        paths.push_back(not_found ? path : real.string());
    };
    for (const File& file : files) add(file.path);
    for (const IncludeResult& include : deck.includes) {
        if (!include.ok()) add(include.path);
    }
    std::sort(paths.begin(), paths.end());
    return static_cast<std::size_t>(std::unique(paths.begin(), paths.end()) - paths.begin());
}

} // namespace

bool load(const LoadOptions& options, Database& db, LoadError& error) {
    const string shown = "\"" + options.path + "\"";
    std::error_code not_found; // (the parser reports a file that is not there)
    if (fs::is_directory(options.path, not_found)) {
        return io_error(error, shown + " is a directory, not a netlist file");
    }

    ParseOptions parse;
    parse.title_line = options.title_line;
    parse.lib_overrides = options.lib_overrides;
    // the load reports a `.prot` region, and reads none of it
    parse.skip_prot = true;
    Deck deck = parse_deck({options.path}, parse);
    if (const Diagnostic* failed = top_io_error(deck)) {
        return io_error(error, "cannot read " + shown + ": " + failed->message);
    }
    for (const auto& file : deck.files) {
        if (file->text.size() > UINT32_MAX) {
            return io_error(error,
                            "\"" + file->path + "\" is larger than 4 GiB, which is not supported");
        }
    }

    Lowering lowering(deck, db);
    if (!lowering.run(options, error)) return false;
    db.distinct_files = distinct_files(db.files, deck);

    db.if_taken = branches_taken(db);
    db.connect_unions = connect_unions(db);

    LoadFacts facts;
    facts.protected_regions = lowering.protected_regions();
    for (const Diag& d : db.diags) {
        if (d.level == Level::Error) ++facts.errors;
    }
    Hier hier;
    std::vector<Diag> diags;
    analyze(db, facts, hier, diags);
    db.hier = std::move(hier);
    db.elem_names.reset(db.defs.size());
    db.net_index.reset(db.defs.size());
    db.dotted_instances.reset();
    dspf::attach_sim_dspf(db, diags);
    db.diags.insert(db.diags.end(), std::make_move_iterator(diags.begin()),
                    std::make_move_iterator(diags.end()));
    return true;
}

} // namespace spice::query
