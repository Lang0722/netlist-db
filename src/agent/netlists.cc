#include "agent/netlists.h"

#include <algorithm>
#include <chrono>
#include <iterator>
#include <set>
#include <system_error>

#include "deck/paths.h"
#include "dspf/back_annotated.h"
#include "view/result_files.h"

namespace spice::agent {

namespace fs = std::filesystem;
using std::size_t;
using std::string;

namespace {

constexpr size_t kMostInMemory = 4;
constexpr std::uint64_t kLargeListing = 200u << 20; // bytes: it is only read when it was named
// Some disks tell the time of a file in whole seconds, and the clock of another machine can be a
// little off: one that was written so shortly before it was read can change without a sign
constexpr std::chrono::seconds kSoon{2};
constexpr std::chrono::seconds kFarOff{60}; // in the future: such a time tells nothing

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

Netlists::Stamp::Stamp(const string& file) {
    std::error_code failed;
    size = fs::file_size(file, failed);
    if (!failed) time = fs::last_write_time(file, failed);
    is_there = !failed;
    if (failed) {
        size = 0;
        time = {};
    }
}

Netlists::Stamps Netlists::stamps_of(const std::vector<string>& files) {
    Stamps all;
    for (const string& file : files) all.emplace_back(file, Stamp(file));
    return all;
}

bool Netlists::is_changed(const Stamps& all) {
    return std::any_of(all.begin(), all.end(),
                       [](const auto& one) { return Stamp(one.first) != one.second; });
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
    const fs::file_time_type start = fs::file_time_type::clock::now();
    query::LoadOptions options;
    options.path = one.how.file;
    options.lib_overrides = one.how.sections;
    options.title_line = one.how.title_line;
    one.netlist = Netlist::load(std::move(options), one.how.more, fault);
    if (one.netlist == nullptr) return false;
    const query::Session& session = one.netlist->session();
    one.files = stamps_of(files_of(session));
    one.is_certain = std::none_of(one.files.begin(), one.files.end(), [&](const auto& file) {
        return file.second.time > start - kSoon && file.second.time < start + kFarOff;
    });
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
    if (one.netlist != nullptr && (!is_read_so(before, how) || is_changed(one.files))) {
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
    const bool was_changed = one.netlist != nullptr && is_changed(one.files);
    string fault;
    if (one.netlist == nullptr || was_changed || !one.is_certain) {
        if (!read(one, fault)) return {fault, true};
        read_results(one, fault);
    } else if (is_changed(one.listings) ||
               (one.how.listing.empty() && view::listings_of(file).size() != one.listings.size())) {
        read_results(one, fault);
    }
    Bench bench(*one.netlist, folder, "");
    Answer answer = agent::call(tool, bench, arguments);
    if (was_changed) {
        answer.text = "(The files of " + bench.file_name(file) +
                      " have changed since the last question: this is about the new ones.)\n" +
                      answer.text;
    }
    return answer;
}

} // namespace spice::agent
