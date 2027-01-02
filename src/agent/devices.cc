// `circuit_devices`: the devices of a level and of all below it that fit a filter, with their
// sizes.
#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "agent/answers.h"
#include "agent/lines.h"
#include "view/device_search.h"

namespace spice::agent {

using std::size_t;
using std::string;

namespace {

constexpr size_t kMost = 100;     // in one answer
constexpr size_t kMostSizes = 20; // kinds of sizes

// `nch w=1u l=40n m=2`
string size_text(const view::SizeCount& size) {
    static constexpr const char* kNames[view::kSizes] = {"w", "l", "nf", "nfin", "value", "m"};
    string text = size.model;
    for (size_t k = 0; k < view::kSizes; ++k) {
        const bool is_known = size.numbers[k] == size.numbers[k]; // (no NaN)
        if (!is_known && size.texts[k].empty()) continue;
        text += string(" ") + kNames[k] + "=" + (is_known ? si(size.numbers[k]) : size.texts[k]);
    }
    return text;
}

// How many there are of each size, the most frequent ones first
Texts size_lines(const view::FoundDevices& found, const string& in_all) {
    std::vector<std::pair<string, view::SizeCount>> all; // (two sizes can be written alike)
    std::map<string, size_t> places;
    for (const view::SizeCount& one : found.sizes) {
        const string text = size_text(one);
        const auto [place, is_new] = places.emplace(text, all.size());
        if (is_new) {
            all.emplace_back(text, one);
            continue;
        }
        view::SizeCount& same = all[place->second].second;
        same.count += one.count;
        same.copies = add_counts(same.copies, one.copies);
    }
    Texts lines;
    const size_t others = found.different_sizes - found.sizes.size() + all.size();
    lines.push_back("By model and size" +
                    (others > kMostSizes
                         ? ", the most frequent " + whole(kMostSizes) + " of " + whole(others)
                         : string()) +
                    ":");
    for (const auto& [text, one] : all) {
        if (lines.size() > kMostSizes) break;
        lines.push_back("  " + whole(one.count) +
                        (in_all.empty() ? "" : " (" + whole(one.copies) + in_all + ")") + ": " +
                        text);
    }
    return lines;
}

// How the names of nets in the filter were read
Texts net_notes(Bench& bench, const view::FoundDevices& found, const string& path) {
    const view::FilterNets& nets = found.nets;
    const auto names_of = [](const char* words, const Texts& names) {
        return string(words) + (names.size() == 1 ? "net " : "nets ") + joined(names, " and ");
    };
    Lines notes;
    if (!nets.on.empty() || !nets.not_on.empty()) {
        string text = nets.on.empty() ? "" : names_of("on the ", nets.on);
        if (!nets.not_on.empty()) {
            text += (text.empty() ? "" : " and ") +
                    (nets.not_on.size() == 1 ? names_of("not on the ", nets.not_on)
                                             : names_of("on none of the ", nets.not_on));
        }
        notes.add("(" + sentence(text) +
                  ", followed through the pins of the blocks into all levels.)");
    }
    if (!nets.open.empty()) {
        notes.add("(Each cell was asked for its own nets with names like " +
                  joined(nets.open, " and ") +
                  ": a net of a level above has the name of the pin there.)");
    }
    if (!nets.unknown.empty()) {
        Texts alike;
        for (size_t k = 0; found.fit == 0 && k < nets.unknown.size(); ++k) {
            string gap;
            view::NameReader reader(bench.navigator(), true);
            const Texts close = reader.close_to(nets.unknown[k], path, gap);
            alike.insert(alike.end(), close.begin(), close.end());
        }
        notes.add("(" + sentence(level_name(path)) + " has no net " +
                  joined(nets.unknown, " and no net ") +
                  (found.fit == 0
                       ? ", and nothing fits in the cells that call one of their nets so."
                       : ": each cell was asked for its own net with this name.") +
                  (alike.empty() ? "" : " Similar names: " + joined(alike)) + ")");
    }
    return notes.lines();
}

} // namespace

bool devices(Bench& bench, const Given& given, string& text) {
    const string *name = given.text("path"), *where = given.text("where");
    const string none, filter = where == nullptr ? none : string(trim(*where));
    const size_t first = given.number("first", 1);
    string path;
    if (!bench.find_level(name == nullptr ? &none : name, path, text)) return false;
    view::FoundDevices found;
    if (!view::search_devices(bench.navigator(), path, filter, first, kMost, found, text)) {
        text += ". The filter takes parts of names and conditions, as nch l<40n m>=2 net=vout";
        return false;
    }
    if (!starts_in(first, found.fit, text)) return false;

    Value part;
    if (!read_answer(found.part, part, text)) return false;
    struct Row {
        const Value* cell;
        const Value* device;
    };
    std::vector<Row> rows;
    Texts lines;
    for (const Value& cell : part["cells"].elements()) {
        for (const Value& device : cell["devices"].elements()) {
            rows.push_back({&cell, &device});
            lines.push_back(text_of(cell["path"]) + " " + line_of(device));
        }
    }
    rows.resize(rows.empty() ? 0 : fitting(lines, 8000));

    // (what a cell has is told once, and how often that is in the circuit)
    const bool has_copies = found.all_copies > found.all;
    const auto in_all = [&](Count copies) {
        return has_copies ? " (" + whole(copies) + " in the circuit)" : string();
    };
    Lines out;
    string head = count(found.all, "device") + in_all(found.all_copies) + " in " +
                  level_name(path) + " and all below";
    if (!filter.empty()) {
        head += ". " + whole(found.fit) +
                (found.fit == 0          ? ""
                 : !found.is_by_instance ? in_all(found.fit_copies)
                 : has_copies            ? " in the circuit"
                                         : "") +
                (found.fit == 1 ? " fits " : " fit ") + filter;
    }
    head += ".";
    if (found.is_by_instance && has_copies) {
        head += " Each copy of a cell was looked at with its own operating point.";
    } else if (has_copies && found.fit > 0) {
        head += " Those of a cell that is used often are listed once.";
    }
    out.add(head).add(net_notes(bench, found, path));
    const bool is_part = rows.size() < found.fit;
    if (is_part && first == 1) {
        out.add(size_lines(found, has_copies && !found.is_by_instance ? " in the circuit" : ""));
    }
    if (is_part) {
        out.add("Here are " + whole(first) + " to " + whole(first + rows.size() - 1) + ":");
    }
    const Value* last = nullptr;
    Elements told(bench, "");
    for (const Row& row : rows) {
        if (row.cell != last) {
            const string cell = text_of((*row.cell)["cell"]);
            const std::uint64_t copies = number_of((*row.cell)["copies"]);
            out.add(level_name(text_of((*row.cell)["path"])) +
                    in_brackets({cell.empty() ? "" : "cell " + cell,
                                 cell.empty() || copies < 2 ? "" : whole(copies) + " copies"}) +
                    ":");
        }
        last = row.cell;
        out.add("  " + std::to_string(number_of((*row.device)["line"])) + " " +
                line_of(*row.device));
        told.add(*row.device);
    }
    text = out.add(told.left_out(0, told.size())).text();
    return true;
}

} // namespace spice::agent
