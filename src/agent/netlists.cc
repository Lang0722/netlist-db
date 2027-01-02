#include "agent/netlists.h"

#include <algorithm>
#include <iterator>

#include "view/result_files.h"

namespace spice::agent {

using std::size_t;
using std::string;

namespace {

constexpr size_t kMostInMemory = 4;
constexpr std::uint64_t kLargeListing = 200u << 20; // bytes: it is only read when it was named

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

// Does a `.lib` line of the netlist take each section that `how` gives another one for?
bool takes_all_sections(const Netlist& netlist, const Reading& how, string& fault) {
    const std::vector<bool>& matched = netlist.session().deck().lib_override_matched;
    const auto unused = std::find(matched.begin(), matched.end(), false);
    if (unused == matched.end()) return true;
    const LibOverride& section = how.sections[static_cast<size_t>(unused - matched.begin())];
    fault = "No .lib line of it takes the section " + section.from +
            (section.file.empty() ? "" : " of " + section.file) +
            ". circuit_overview has those that it takes.";
    return false;
}

} // namespace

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

std::unique_ptr<Netlist> Netlists::read(const Reading& how, string& fault) {
    size_t others = 0;
    for (auto other = std::next(all_.rbegin()); other != all_.rend(); ++other) {
        if (other->netlist != nullptr && ++others == kMostInMemory) other->netlist.reset();
    }
    query::LoadOptions options;
    options.path = how.file;
    options.more = how.more;
    options.lib_overrides = how.sections;
    options.title_line = how.title_line;
    // (the netlist before this one most often has the same files with models)
    for (const One& one : all_) {
        if (one.netlist != nullptr) options.before = one.netlist->parsed();
    }
    return Netlist::load(std::move(options), fault);
}

void Netlists::read_results(One& one, string& fault) {
    const bool is_named = !one.how.listing.empty();
    view::Navigator& in = one.netlist->navigator();
    in.results("");
    one.listings.clear();
    for (const string& file :
         is_named ? std::vector<string>{one.how.listing} : view::listings_of(one.how.file)) {
        one.listings.emplace_back(file, FileStamp::of(file));
    }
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

bool Netlists::has_new_results(const One& one) {
    return (one.how.listing.empty() &&
            view::listings_of(one.how.file).size() != one.listings.size()) ||
           std::any_of(one.listings.begin(), one.listings.end(), [](const auto& listing) {
               return listing.second.changed(FileStamp::of(listing.first)) != Changed::No;
           });
}

bool Netlists::open(const Reading& how, string& fault) {
    One& one = one_of(how.file);
    fault.clear();
    if (one.netlist != nullptr && is_read_so(one.how, how)) {
        Changed files = Changed::No;
        if (!one.netlist->read_again(files, fault)) return false;
        if (!takes_all_sections(*one.netlist, how, fault)) return false;
    } else {
        std::unique_ptr<Netlist> netlist = read(how, fault);
        if (netlist == nullptr || !takes_all_sections(*netlist, how, fault)) return false;
        one.netlist = std::move(netlist);
    }
    one.how = how;
    string none;
    read_results(one, how.listing.empty() && how.point == 0 ? none : fault);
    return true;
}

Answer Netlists::call(const Tool& tool, const string& file, const string& folder,
                      const Value& arguments) {
    One& one = one_of(file);
    string fault;
    Changed files = Changed::Maybe; // (nobody knows what they were, if it is not in memory)
    if (one.netlist == nullptr) {
        one.netlist = read(one.how, fault);
        if (one.netlist == nullptr) return {fault, true};
    } else if (!one.netlist->read_again(files, fault)) {
        return {fault, true};
    }
    if (files != Changed::No || has_new_results(one)) read_results(one, fault);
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
