#include "query/load.h"

#include <algorithm>
#include <filesystem>
#include <mutex>
#include <system_error>
#include <utility>

#include "deck/paths.h"
#include "query/connect.h"
#include "query/dspf/back_annotated/attach.h"
#include "query/dspf/included/attach.h"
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

// The included DSPF files that the parser got without their parasitic
// lines (`dspf::read_included`), by path. The parser asks on its threads,
// several at once.
class IncludedReads {
  public:
    // `ParseOptions::supply`: the text of a file that is a DSPF. The
    // parser reads any other file itself.
    bool supply(const string& path, SuppliedText& supplied) {
        if (!dspf::is_dspf_file(path)) return false;
        dspf::IncludedRead read;
        if (dspf::read_included(path, supplied.text, read, supplied.error)) {
            const std::lock_guard<std::mutex> held(lock_);
            reads_.emplace_back(path, std::move(read));
        }
        return true;
    }

    // The reads, each with its file of `deck`, in the order of the files.
    // The line map of each goes to its file of `files`.
    std::vector<dspf::IncludedFile> by_file(const Deck& deck, std::vector<File>& files) {
        std::vector<dspf::IncludedFile> included;
        for (auto& entry : reads_) {
            const string& path = entry.first;
            dspf::IncludedRead& read = entry.second;
            const auto file = std::find_if(deck.files.begin(), deck.files.end(), [&](auto& f) {
                return f->section.empty() && f->path == path;
            });
            if (file == deck.files.end()) continue;
            const auto index = static_cast<std::uint32_t>(file - deck.files.begin());
            files[index].lines = std::move(read.lines);
            included.push_back({index, std::move(read)});
        }
        std::stable_sort(included.begin(), included.end(),
                         [](const auto& a, const auto& b) { return a.file < b.file; });
        return included;
    }

  private:
    std::mutex lock_;
    std::vector<std::pair<string, dspf::IncludedRead>> reads_;
};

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
    IncludedReads dspf_reads;
    parse.supply = [&](const string& path, SuppliedText& supplied) {
        return dspf_reads.supply(path, supplied) ||
               (options.texts && options.texts(path, supplied));
    };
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
    std::vector<dspf::IncludedFile> included = dspf_reads.by_file(deck, db.files);
    if (!lowering.run(options, error)) return false;
    db.distinct_files = distinct_files(db.files, deck);
    // (before the `.connect` outcomes and the hierarchy analysis: the
    // nodes of the blocks are nodes of the netlist, and their parasitics
    // are not devices)
    dspf::attach_included(db, std::move(included), lowering.file_defs(), db.diags);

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
