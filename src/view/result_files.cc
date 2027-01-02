#include "view/result_files.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <map>
#include <string_view>
#include <system_error>
#include <utility>

#include "text/chars.h"

namespace spice::view {

namespace fs = std::filesystem;
using std::size_t;
using std::string;
using std::string_view;
using Time = fs::file_time_type;

namespace {

constexpr size_t kMostOthers = 20;
constexpr size_t kMostFiles = 200; // of a netlist, whose times are read
// The clock of another machine can be a little off
constexpr std::chrono::seconds kSoon{3};

size_t digits_at_end(string_view text) {
    size_t n = 0;
    while (n < text.size() && is_ascii_digit(text[text.size() - 1 - n])) ++n;
    return n;
}

// Waveforms (`.tr0`, `.ac1`, `.raw`), and what `.measure` gives (`.mt0`)
bool is_result(string_view name) {
    const size_t dot = name.rfind('.');
    if (dot == string_view::npos) return false;
    string_view ending = name.substr(dot + 1);
    if (equals_ignore_case(ending, "raw")) return true;
    const size_t digits = digits_at_end(ending);
    ending.remove_suffix(digits);
    return digits > 0 && is_one_of(ascii_lower(ending), {"tr", "sw", "ac", "mt", "ms", "ma"});
}

// How a simulator calls the results of this file, before their endings
bool is_of(const string& deck, const string& name) {
    const string stem = fs::path(name).stem().string();
    return equals_ignore_case(stem, fs::path(deck).stem().string()) ||
           equals_ignore_case(stem, fs::path(deck).filename().string());
}

// When these files were changed last
Time last_change(const std::vector<string>& files) {
    Time last = Time::min();
    for (size_t k = 0; k < std::min(files.size(), kMostFiles); ++k) {
        std::error_code failed;
        const Time time = fs::last_write_time(files[k], failed);
        if (!failed) last = std::max(last, time);
    }
    return last;
}
bool is_before(Time time, Time change) { return change != Time::min() && time < change - kSoon; }

struct Result {
    string name;
    std::uint64_t size = 0;
    Time time = Time::min();
    bool is_old = false;
};

string number_of(const string& name) {
    const size_t digits = digits_at_end(name);
    string number = name.substr(name.size() - digits);
    return string(20 - std::min<size_t>(20, digits), '0') + number; // (so 9 is before 10)
}

// Those of one kind go together, in the order of the first one of each
std::vector<ResultRuns> runs_of(const std::vector<Result>& all) {
    std::map<std::pair<bool, string>, size_t> places;
    std::vector<std::vector<const Result*>> groups;
    for (const Result& one : all) {
        const string kind =
            ascii_lower(one.name.substr(0, one.name.size() - digits_at_end(one.name)));
        const auto [place, is_new] =
            places.emplace(std::make_pair(one.is_old, kind), groups.size());
        if (is_new) groups.emplace_back();
        groups[place->second].push_back(&one);
    }
    std::vector<ResultRuns> runs;
    for (std::vector<const Result*>& group : groups) {
        std::stable_sort(group.begin(), group.end(), [](const Result* a, const Result* b) {
            return number_of(a->name) < number_of(b->name);
        });
        ResultRuns run{group.front()->name, group.back()->name, group.size(), 0,
                       group.front()->is_old};
        for (const Result* one : group) run.size = std::max(run.size, one->size);
        runs.push_back(std::move(run));
    }
    return runs;
}

} // namespace

ResultFiles result_files(const string& deck, const std::vector<string>& files) {
    std::vector<Result> own, others;
    std::error_code failed;
    fs::directory_iterator folder(fs::path(deck).parent_path(), failed);
    for (; !failed && folder != fs::directory_iterator(); folder.increment(failed)) {
        Result one;
        one.name = folder->path().filename().string();
        if (is_result(one.name)) (is_of(deck, one.name) ? own : others).push_back(std::move(one));
    }
    if (!own.empty()) {
        const Time change = last_change(files);
        for (Result& one : own) {
            const fs::path path = fs::path(deck).parent_path() / one.name;
            std::error_code none;
            one.time = fs::last_write_time(path, none);
            one.size = none ? 0 : fs::file_size(path, none);
            one.is_old = is_before(one.time, change);
        }
    }
    std::sort(own.begin(), own.end(), [](const Result& a, const Result& b) {
        return std::tie(b.time, a.name) < std::tie(a.time, b.name);
    });
    std::sort(others.begin(), others.end(),
              [](const Result& a, const Result& b) { return a.name < b.name; });
    ResultFiles answer;
    answer.own = runs_of(own);
    answer.others = runs_of(others);
    if (answer.others.size() > kMostOthers) {
        answer.more = answer.others.size() - kMostOthers;
        answer.others.resize(kMostOthers);
    }
    return answer;
}

std::vector<string> listings_of(const string& deck) {
    std::vector<string> found;
    for (const fs::path& stem : {fs::path(deck).replace_extension(), fs::path(deck)}) {
        const string file = stem.string() + ".lis";
        std::error_code failed;
        if (fs::is_regular_file(file, failed) && (found.empty() || found.front() != file)) {
            found.push_back(file);
        }
    }
    return found;
}

bool is_outdated(const string& result, const std::vector<string>& files) {
    std::error_code failed;
    const Time time = fs::last_write_time(result, failed);
    return !failed && is_before(time, last_change(files));
}

} // namespace spice::view
