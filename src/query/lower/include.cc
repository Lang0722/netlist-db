// The walk into included files: which files are being read (an include
// cycle), the limits of includes, the first visit of a file (its
// diagnostics are reported once), and each read of a file with the include
// line that made it, which names the lines of a statement read twice.
#include <algorithm>

#include "query/lower/lowering.h"
#include "query/show.h"

namespace spice::query {

namespace {

using std::string;

// A file in a diagnostic: its path, and the section of a `.lib` section.
string shown_file(const SourceFile& file) {
    if (file.section.empty()) return file.path;
    return file.path + " (section " + file.section + ")";
}

} // namespace

// Follows the include line `line` into the definition of `at`.
void Lowering::include(const Include& line, const Place& at) {
    const IncludeResult& result = deck_.includes[line.request];
    if (!result.ok()) {
        if (at.report) include_error(result, at);
        return;
    }
    // The parser reads a file once, so it does not see an include cycle:
    // this walk, in the order of the deck, finds it and does not follow it.
    if (std::find(reading_.begin(), reading_.end(), result.file) != reading_.end()) {
        if (at.report) include_cycle(result.file, line, at);
        return;
    }
    Diagnostic past_limit;
    switch (limits_.step(reading_.size(), db_.files[result.file].text.size(), past_limit)) {
    case IncludeLimits::Step::Follow: read_included(result.file, line, at); break;
    case IncludeLimits::Step::Skip:
        report(Level::Error, "include_limit", past_limit.message, loc(at, line.pos.line));
        break;
    case IncludeLimits::Step::SkipQuietly: break;
    }
}

// Lowers the included file `file` into the definition of `at`.
void Lowering::read_included(std::uint32_t file, const Include& line, const Place& at) {
    bool first_visit = !visited_[file];
    visited_[file] = true;
    std::uint32_t outer = site_;
    site_ = static_cast<std::uint32_t>(sites_.size());
    sites_.push_back(IncludeSite{loc(at, line.pos.line), outer});
    reading_.push_back(file);
    file_defs_[file].push_back(at.def);
    if (first_visit) non_utf8(file);
    scope(deck_.files[file]->root, Place{file, at.def, at.depth, first_visit});
    reading_.pop_back();
    site_ = outer;
}

// Reports that the file of `at` includes the file `again`, which is being
// lowered (it includes the file of `at`, directly or not).
void Lowering::include_cycle(std::uint32_t again, const Include& line, const Place& at) {
    auto from = std::find(reading_.begin(), reading_.end(), again);
    string chain;
    for (auto file = from; file != reading_.end(); ++file) {
        chain += "\"" + shown_file(*deck_.files[*file]) + "\" -> ";
    }
    string included = shown_file(*deck_.files[again]);
    report(Level::Error, "include_cycle",
           "circular include: " + chain + "\"" + included + "\". The include of \"" + included +
               "\" in \"" + shown_file(*deck_.files[at.file]) + "\" was skipped",
           loc(at, line.pos.line));
}

// Each read has a chain of include lines from the top file. Only the lines
// where the two chains differ are named (`a.sp` included twice from
// `main.sp`, and `sub.sp` from `a.sp`: "through the include line at
// main.sp:2 and again through the include line at main.sp:3"), so no line
// is named twice.
std::string Lowering::read_twice(LocIdx a, LocIdx b, std::uint32_t a_site,
                                 std::uint32_t b_site) const {
    if (!(a == b)) return {};
    // the reads of a read's chain, from the top file in
    auto reads = [&](std::uint32_t site) {
        std::vector<std::uint32_t> sites;
        for (; site != kTopFile; site = sites_[site].outer) sites.push_back(site);
        std::reverse(sites.begin(), sites.end());
        return sites;
    };
    std::vector<std::uint32_t> a_reads = reads(a_site);
    std::vector<std::uint32_t> b_reads = reads(b_site);
    // where the chains part (neither starts with the other: a file that
    // includes itself is an include cycle, which is not followed)
    std::size_t parts = 0;
    while (parts < a_reads.size() && parts < b_reads.size() && a_reads[parts] == b_reads[parts]) {
        ++parts;
    }
    if (parts == a_reads.size() || parts == b_reads.size()) return {};
    auto lines_after_parting = [&](const std::vector<std::uint32_t>& chain) {
        std::vector<LocIdx> lines;
        for (std::size_t k = parts; k < chain.size(); ++k) lines.push_back(sites_[chain[k]].line);
        return lines;
    };
    std::vector<LocIdx> a_lines = lines_after_parting(a_reads);
    std::vector<LocIdx> b_lines = lines_after_parting(b_reads);
    // the lines of `own` that `other` does not have, in words
    auto named = [&](const std::vector<LocIdx>& own, const std::vector<LocIdx>& other) {
        std::vector<string> only;
        for (LocIdx line : own) {
            if (std::find(other.begin(), other.end(), line) == other.end()) {
                only.push_back(loc_text(line));
            }
        }
        // (not expected: two reads part at two include lines of one read
        // of a file)
        if (only.empty()) only.push_back(loc_text(own[0]));
        string last = std::move(only.back());
        only.pop_back();
        if (only.empty()) return "the include line at " + last;
        return "the include lines at " + join(only, ", ") + " and " + last;
    };
    return "\"" + db_.files[a.file].path + "\" is read twice: through " + named(a_lines, b_lines) +
           " and again through " + named(b_lines, a_lines) +
           " (HSPICE reads a file again at each `.include` or `.lib` call)";
}

std::string Lowering::twice_or_first(LocIdx first, LocIdx second, std::uint32_t first_site,
                                     std::uint32_t second_site) const {
    std::string twice = read_twice(first, second, first_site, second_site);
    return twice.empty() ? "the first is at " + loc_text(first) : twice;
}

} // namespace spice::query
