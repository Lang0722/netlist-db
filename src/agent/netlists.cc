#include "agent/netlists.h"

#include <algorithm>
#include <iterator>
#include <set>

#include "deck/paths.h"
#include "dspf/back_annotated.h"
#include "view/result_files.h"

namespace spice::agent {

using std::size_t;
using std::string;

namespace {

constexpr size_t kMostInMemory = 4;
constexpr std::uint64_t kLargeListing = 200u << 20; // bytes: it is only read when it was named

// The files that a netlist was read from, and those that were missing, where they could come
std::vector<string> files_of(const query::Session& session) {
    std::set<string> files, folders;
    for (const auto& file : session.deck().files) {
        files.insert(file->path);
        folders.insert(folder_of(file->path));
    }
    for (const IncludeResult& one : session.deck().includes) {
        if (one.ok() || one.path.empty()) continue;
        for (const string& folder : folders) files.insert(join_path(folder, one.path));
    }
    for (const dspf::SimDspfOption& one : dspf::sim_dspf_options(session.netlist())) {
        files.insert(join_path(folder_of(one.in->path), one.file));
    }
    return {files.begin(), files.end()};
}

bool are_same(const std::vector<LibOverride>& a, const std::vector<LibOverride>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                      [](const LibOverride& one, const LibOverride& other) {
                          return one.file == other.file && one.from == other.from &&
                                 one.to == other.to;
                      });
}
bool is_read_so(const Reading& one, const Reading& other) {
    return one.title_line == other.title_line && one.more == other.more &&
           are_same(one.sections, other.sections);
}

} // namespace

Netlists::Stamps Netlists::stamps_of(const std::vector<string>& files) {
    Stamps all;
    for (const string& file : files) all.emplace_back(file, FileStamp::of(file));
    return all;
}

Changed Netlists::changed(const Stamps& all) {
    Changed found = Changed::No;
    for (const auto& [file, stamp] : all) {
        found = std::max(found, stamp.changed(FileStamp::of(file)));
    }
    return found;
}

// (it goes to the end: nobody has asked about the others for a longer time)
Netlists::One& Netlists::one_of(const string& file) {
    const auto found = std::find_if(all_.begin(), all_.end(),
                                    [&](const One& one) { return one.how.file == file; });
    if (found == all_.end()) {
        all_.emplace_back().how.file = file;
    } else {
        all_.splice(all_.end(), all_, found);
    }
    return all_.back();
}

bool Netlists::read(One& one, string& fault) {
    one.netlist.reset();
    size_t others = 0;
    for (auto other = std::next(all_.rbegin()); other != all_.rend(); ++other) {
        if (other->netlist != nullptr && ++others == kMostInMemory) other->netlist.reset();
    }
    query::LoadOptions options;
    options.path = one.how.file;
    options.lib_overrides = one.how.sections;
    options.title_line = one.how.title_line;
    one.netlist = Netlist::load(std::move(options), one.how.more, fault);
    if (one.netlist == nullptr) return false;
    one.files = stamps_of(files_of(one.netlist->session()));
    return true;
}

void Netlists::read_results(One& one, string& fault) {
    const bool is_named = !one.how.listing.empty();
    view::Navigator& in = one.netlist->navigator();
    in.results("");
    one.listings = stamps_of(is_named ? std::vector<string>{one.how.listing}
                                      : view::listings_of(one.how.file));
    for (const auto& [file, stamp] : one.listings) {
        if (!is_named && stamp.size > kLargeListing) continue;
        Value answer;
        if (read_answer(in.results(file), answer, fault) &&
            (one.how.point == 0 || read_answer(in.point(one.how.point - 1), answer, fault))) {
            fault.clear();
            return;
        }
        in.results("");
        fault = file + " is not used. " + fault;
    }
}

bool Netlists::open(const Reading& how, string& fault) {
    One& one = one_of(how.file);
    const Reading before = one.how;
    if (one.netlist != nullptr && (!is_read_so(before, how) || changed(one.files) != Changed::No)) {
        one.netlist.reset();
    }
    one.how = how;
    fault.clear();
    if (one.netlist == nullptr && !read(one, fault)) return one.how = before, false;
    const std::vector<bool>& matched = one.netlist->session().deck().lib_override_matched;
    const auto unused = std::find(matched.begin(), matched.end(), false);
    if (unused != matched.end()) {
        const LibOverride& section = how.sections[static_cast<size_t>(unused - matched.begin())];
        fault = "No .lib line of it takes the section " + section.from +
                (section.file.empty() ? "" : " of " + section.file) +
                ". circuit_overview has those that it takes.";
        one.netlist.reset();
        one.how = before;
        return false;
    }
    string none;
    read_results(one, how.listing.empty() && how.point == 0 ? none : fault);
    return true;
}

Answer Netlists::call(const Tool& tool, const string& file, const string& folder,
                      const Value& arguments) {
    One& one = one_of(file);
    // (nobody knows what they were, if it is not in memory)
    const Changed files = one.netlist != nullptr ? changed(one.files) : Changed::Maybe;
    string fault;
    if (files != Changed::No) {
        if (!read(one, fault)) return {fault, true};
        read_results(one, fault);
    } else if (changed(one.listings) != Changed::No ||
               (one.how.listing.empty() && view::listings_of(file).size() != one.listings.size())) {
        read_results(one, fault);
    }
    Bench bench(*one.netlist, folder, "");
    Answer answer = agent::call(tool, bench, arguments);
    if (files == Changed::Yes) {
        answer.text = "(The files of " + bench.file_name(file) +
                      " have changed since the last question: this is about the new ones.)\n" +
                      answer.text;
    }
    return answer;
}

} // namespace spice::agent
