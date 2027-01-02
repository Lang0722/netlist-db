// `circuit_level`: one level of the circuit. Of a small one each element, and of a large one what
// is alike in one row.
#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "agent/answers.h"
#include "agent/lines.h"
#include "agent/part.h"
#include "agent/rows.h"
#include "text/chars.h"

namespace spice::agent {

using std::size_t;
using std::string;

namespace {

constexpr size_t kFewElements = 40;   // that are told one by one
constexpr size_t kMostElements = 200; // in one answer, and rows
constexpr size_t kMostAtOnce = 2000;  // of a level that is read as a whole

// A parameter as it is written in a list, by its name in small letters
std::map<string, const Value*> by_name(const Value& list) {
    std::map<string, const Value*> all;
    for (const auto& [name, value] : list.members()) all.emplace(ascii_lower(name), &value);
    return all;
}

// `wp='2*wn'=800n (default), l=30n`
string parameters_of(const Value& level) {
    const auto passed = by_name(level["passed"]), calculated = by_name(level["calculated"]);
    std::set<string> told;
    Texts all;
    const Value none;
    const auto add = [&](const string& name, const Value& value, bool is_default) {
        const string key = ascii_lower(name);
        const auto number = calculated.find(key);
        if (!told.insert(key).second) return;
        all.push_back(name + "=" +
                      value_text(value, number == calculated.end() ? none : *number->second) +
                      (is_default ? " (default)" : ""));
    };
    for (const auto& [name, value] : level["defaults"].members()) {
        const auto given = passed.find(ascii_lower(name));
        add(name, given == passed.end() ? value : *given->second, given == passed.end());
    }
    for (const auto& [name, value] : level["passed"].members()) add(name, value, false);
    return joined(all);
}

// A net above a level by its full name. (Below a top cell the level has it without that cell, as a
// simulator names it)
string net_above(const Value& level, const string& net) {
    const string top = text_of(level["top"]);
    const std::vector<Value>& globals = level["globals"].elements();
    const bool is_global = std::any_of(globals.begin(), globals.end(), [&](const Value& one) {
        return equals_ignore_case(text_of(one), net);
    });
    return is_global ? net : path_of(top, net);
}

// `Ports in their order: in = vin (in), out (out)`
string ports_of(const Value& level) {
    std::vector<query::NamePair> ports;
    for (const Value& port : level["ports"].elements()) {
        const string name = text_of(port[0]), above = text_of(port[1]);
        const bool is_same = above.empty() || equals_ignore_case(above, name);
        ports.emplace_back(name, (is_same ? "" : " = " + net_above(level, above)) +
                                     in_brackets({text_of(port[2])}));
    }
    if (ports.empty()) return "";
    const Texts all = with_buses(ports);
    return (all.size() == ports.size()
                ? "Ports in their order: "
                : whole(ports.size()) +
                      " ports in their order, a bus in the place of its first: ") +
           joined(all);
}

// What it is, and how often the circuit has it
string title_of(Bench& bench, const Value& level, const Value& cells) {
    const string path = text_of(level["path"]), cell = text_of(level["cell"]),
                 each = count(number_of(level["mosfets"]), "transistor");
    if (path.empty()) return "The top level of " + bench.file() + ": " + each + " in all.";
    const std::uint64_t alike = number_of(level["copies"]); // with the same parameters
    std::uint64_t all = alike;
    for (const Value& one : cells.elements()) {
        if (text_of(one["cell"]) == cell) all = std::max(all, number_of(one["copies"]));
    }
    const string place = cell + " (" + bench.place_of(level) + ")";
    if (path[0] == '(') {
        return path + " is the cell " + place + ", which nothing uses: " + each + ".";
    }
    if (path == text_of(level["top"])) { // (the netlist has no top level)
        return "The top cell " + place + ": " + each + ".";
    }
    string text = path + " is an instance of the cell " + place + ": " + each;
    if (all < 2) return text + "; the circuit has it once.";
    text += " each, and " + whole(all) + " copies in the circuit";
    if (all > alike) text += ", " + whole(alike) + " of them with these parameters";
    return text + ".";
}

// Whether the rows tell more of a level with `all` elements than a line for each of them. (In the
// schematic of an analog block hardly anything is alike, and a row has no operating point)
bool are_better(const LevelRows& rows, std::uint64_t all, bool has_point) {
    if (all > kMostAtOnce) return true;
    const std::uint64_t alike = all > kMostElements ? 2 : 4; // how many are in a row
    return rows.total > 0 && rows.total * alike < all && (all > kMostElements || !has_point);
}

// Those that are alike in one row
bool folded(const Value& level, LevelRows rows, size_t first, Lines& lines, string& fault) {
    if (rows.total == 0) {
        lines.add("It has " + count(number_of(level["count"]), "element") +
                  ", all of them resistors and capacitors of wires, as an extraction writes them. "
                  "(circuit_devices lists them.)");
        return true;
    }
    if (!starts_in(first, rows.total, fault)) return false;
    rows.rows.resize(rows.rows.empty() ? 0 : fitting(rows.rows));
    lines.add("It has " + count(number_of(level["count"]), "element") + ": " +
              kinds_text(rows.kinds, 30) + "." +
              (rows.wires > 0 ? " Of the wires of an extraction " + count(rows.wires, "line") +
                                    " are not among them."
                              : ""));
    lines.add("Those that are alike are in one row, {i} is their number" +
              part_text(first, rows.rows.size(), rows.total) + ":");
    lines.add(rows.rows);
    lines.add(
        "(circuit_level with only tells of single ones more: their lines, values and "
        "operating points. circuit_devices finds devices by a filter.)");
    lines.add(rows.notes);
    return true;
}

} // namespace

bool level(Bench& bench, const Given& given, string& text) {
    view::Navigator& in = bench.navigator();
    string path;
    if (!bench.find_level(given.text("path"), path, text)) return false;
    const size_t first = given.number("first", 1);
    if (const Texts* only = given.texts("only")) {
        Selection selection;
        return split(bench, path, *only, selection, text) &&
               part_text(bench, path, selection, first, false, text);
    }
    Value one, checks, cells;
    if (!read_answer(in.children(path, kMostAtOnce), one, text)) return false;
    const std::vector<Value>& elements = one["elements"].elements();
    const std::uint64_t all = number_of(one["count"]);
    Lines lines;
    if (is_yes(one["definitions"])) {
        Texts some = top_cells(one);
        const size_t count = some.size();
        if (!starts_in(first, count, text)) return false;
        some.erase(some.begin(), some.begin() + static_cast<std::ptrdiff_t>(first - 1));
        some.resize(some.empty() ? 0 : fitting(some));
        const size_t last = first - 1 + some.size();
        lines.add("This file only defines cells. Its top cells, the largest first" +
                  part_text(first, some.size(), count) + ":");
        lines.add(some);
        if (last < count) {
            lines.add("… and " + whole(count - last) +
                      " more (go on with first: " + std::to_string(last + 1) + ")");
        }
        text = lines.text();
        return true;
    }
    if (!read_answer(in.checks(path), checks, text) || !read_answer(in.cells(), cells, text)) {
        return false;
    }
    lines.add(title_of(bench, one, cells)).add(ports_of(one));
    if (const string params = parameters_of(one); !params.empty()) {
        lines.add("Parameters: " + params);
    }
    Elements few(bench, text_of(one["file"]));
    few.add(elements);
    few.sort();
    LevelRows rows;
    if (all > kFewElements && !level_rows(bench, path, first, kMostElements, rows, text)) {
        return false;
    }
    Lines list;
    if (!(are_better(rows, all, few.has_point(0, few.size()))
              ? folded(one, std::move(rows), first, list, text)
              : few.write(list, first, "Elements", text))) {
        return false;
    }
    lines.add(list.lines()).add(to_match(one["matches"])).add(volts_text(one["volts"]));
    lines.add(checks_here(checks, one, bench));
    lines.add(checks_of_line(checks, path, bench));
    size_t own = 0;
    for (const Value& check : checks["rows"].elements()) {
        own += check["definition"] == one["definition"];
    }
    if (const std::uint64_t found = found_count(checks); found > own) {
        lines.add((path.empty() ? "Checks of the whole netlist: "
                                : "Checks in it and in all levels below: ") +
                  whole(found) + " (circuit_checks" + (path.empty() ? "" : " with this path") +
                  ")");
    }
    text = lines.text();
    return true;
}

} // namespace spice::agent
