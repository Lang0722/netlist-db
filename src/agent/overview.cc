// `circuit_overview`: what the netlist is, before anything else is asked.
#include <algorithm>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "agent/answers.h"
#include "agent/lines.h"
#include "agent/rows.h"
#include "view/result_files.h"

namespace spice::agent {

using std::size_t;
using std::string;

namespace {

constexpr size_t kMostLines = 60; // of the top level, of the cells
constexpr size_t kMostPoints = 20;

// `.tran 10p 40n (ldo.sp:92)`
Texts commands_of(const Value& simulation, const Bench& bench) {
    Texts commands;
    for (const char* list : {"analyses", "measures"}) {
        for (const Value& one : simulation[list].elements()) {
            commands.push_back(text_of(one["text"]) + " (" + bench.place_of(one) + ")");
        }
    }
    return commands;
}

// `name=text` of each
string settings(const Value& list, size_t most) {
    Texts all;
    for (const Value& one : list.elements()) {
        all.push_back(text_of(one["name"]) + (one.has("text") ? "=" + text_of(one["text"]) : ""));
    }
    return first_of(all, most);
}

// The operating points of a listing in a few words each: `125 °C`, `vdd = 1.6, 25 °C`, `at 10ns`
Texts names_of_points(const std::vector<Value>& points) {
    const auto is_many = [&](const char* key) {
        return std::any_of(points.begin(), points.end(),
                           [&](const Value& one) { return one[key] != points.front()[key]; });
    };
    const bool are_runs = is_many("run"), are_titles = is_many("title");
    std::map<string, size_t> seen;
    Texts names;
    for (const Value& one : points) {
        Texts words;
        if (are_runs) {
            const string title = text_of(one["title"]);
            words.push_back(are_titles && !title.empty()
                                ? title
                                : "run " + std::to_string(number_of(one["run"])));
        }
        if (one.has("sweep")) words.push_back(text_of(one["sweep"]));
        if (one.has("time")) words.push_back("at " + si(real_of(one["time"]), 4) + "s");
        if (one.has("temperature")) words.push_back(plain(real_of(one["temperature"]), 4) + " °C");
        string name = words.empty() ? "the only one" : joined(words);
        if (const size_t n = ++seen[name]; n > 1) name += " (" + std::to_string(n) + ")";
        names.push_back(std::move(name));
    }
    return names;
}

string point_text(Bench& bench) {
    Value result;
    string fault;
    if (!read_answer(bench.navigator().open_results(), result, fault) || !result.has("file")) {
        return "No operating point of a simulation is shown.";
    }
    const std::vector<Value>& points = result["points"].elements();
    const size_t open = number_of(result["open"]);
    const Texts names = names_of_points(points);
    const string file = text_of(result["file"]);
    string text = "Operating point: " + file + ", ";
    if (names.size() > 1) {
        text += "point " + std::to_string(open + 1) + " of " + std::to_string(names.size()) + ": ";
    }
    if (open < names.size()) text += names[open];
    if (result.has("power")) text += ", power " + si(real_of(result["power"]), 4) + " W";
    Texts others;
    for (size_t k = 0; k < names.size(); ++k) {
        if (k != open) others.push_back("point " + std::to_string(k + 1) + ": " + names[k]);
    }
    if (!others.empty()) text += " (the others are " + few_of(others, kMostPoints) + ")";
    if (is_yes(result["isOld"])) {
        text +=
            " The netlist was changed after this simulation: the values can be those of other "
            "sizes.";
    }
    if (const std::uint64_t odd = number_of(result["odd"]); odd > 0) {
        text += " " + count(odd, "device") + (odd == 1 ? " does" : " do") +
                " not fit the netlist: it can be the simulation of another version.";
    }
    if (open < points.size() && !is_yes(points[open]["devices"])) {
        text +=
            " It has only the voltages of the nets: the netlist needs the command .op for the "
            "devices.";
    }
    return text;
}

// What the netlist simulates, and how
Texts simulated(Bench& bench) {
    Value simulation;
    string fault;
    Lines lines;
    if (!read_answer(bench.navigator().simulation(), simulation, fault)) {
        return {sentence(fault), point_text(bench)};
    }
    const Texts commands = commands_of(simulation, bench);
    lines.add(commands.empty() ? "The netlist has no analysis."
                               : "What is simulated:\n" + first_of(commands, kMostLines, "\n"));
    Texts temperatures, libraries;
    for (const Value& one : simulation["temperatures"].elements()) {
        temperatures.push_back(plain(real_of(one), 6));
    }
    if (!temperatures.empty()) lines.add("Temperature: " + joined(temperatures) + " °C");
    for (const Value& one : simulation["libraries"].elements()) {
        libraries.push_back(text_of(one["section"]) + " of " + text_of(one["library"]) + " (" +
                            bench.place_of(one) + ")");
    }
    if (!libraries.empty()) {
        lines.add("Sections of libraries (the corner): " + first_of(libraries, 30));
    }
    if (const string options = settings(simulation["options"], 60); !options.empty()) {
        lines.add("Options: " + options);
    }
    if (const string params = settings(simulation["params"], 80); !params.empty()) {
        lines.add("Parameters: " + params);
    }
    if (const size_t runs = bench.netlist().session().netlist().alters.size(); runs > 0) {
        lines.add(count(runs, ".alter block") + (runs == 1 ? " changes" : " change") +
                  " the netlist for more runs: the answers are about the first run.");
    }
    return lines.add(point_text(bench)).lines();
}

string runs_text(const std::vector<view::ResultRuns>& all, bool have_sizes) {
    Texts texts;
    for (const view::ResultRuns& one : all) {
        const bool are_many = one.count > 1;
        texts.push_back(
            (are_many ? one.from + " to " + one.to : one.from) +
            in_brackets({are_many ? count(one.count, "file") : "",
                         have_sizes ? (are_many ? "up to " : "") + bytes(one.size) : ""}));
    }
    return joined(texts);
}

// What simulations of it have left beside it
Texts results(const Bench& bench, const std::vector<string>& files) {
    const view::ResultFiles found = view::result_files(bench.file(), files);
    std::vector<view::ResultRuns> now, old;
    for (const view::ResultRuns& one : found.own) (one.is_old ? old : now).push_back(one);
    Lines lines;
    if (!now.empty()) {
        lines.add("Results of a simulation, beside the netlist: " + runs_text(now, true));
    }
    if (!old.empty()) {
        lines.add("Results from before the last change of the netlist: " + runs_text(old, true));
    }
    if (!found.others.empty()) {
        lines.add("Results of other files in this folder: " + runs_text(found.others, false) +
                  (found.more > 0 ? ", and " + whole(found.more) + " more" : ""));
    }
    return lines.lines();
}

// The files that it is in
string files_text(const Bench& bench, const std::vector<string>& files) {
    Texts others;
    for (const string& file : files) {
        if (file != bench.file()) others.push_back(bench.file_name(file));
    }
    if (others.empty()) return "";
    return "It includes " + count(others.size(), "file") + ": " + first_of(others, 30);
}

// What is at the top
bool top_level(Bench& bench, const Value& top, Lines& lines, string& fault) {
    const std::uint64_t all = number_of(top["count"]);
    const std::vector<Value>& elements = top["elements"].elements();
    if (is_yes(top["definitions"])) {
        lines.add("The file only defines cells. Its top cells:");
        for (size_t k = 0; k < elements.size() && k < kMostLines; ++k) {
            lines.add(text_of(elements[k]["name"]) + " (" +
                      count(number_of(elements[k]["mosfets"]), "transistor") + ")");
        }
        if (elements.size() > kMostLines) {
            lines.add("… and " + whole(elements.size() - kMostLines) +
                      " more (circuit_level with path \"\")");
        }
        return true;
    }
    if (all <= kMostLines) {
        Elements few(bench, bench.file());
        few.add(elements);
        few.sort();
        lines.add("Top level:");
        for (size_t k = 0; k < few.size(); ++k) lines.add(few.line(k));
        lines.add(few.left_out(0, few.size()));
        return true;
    }
    LevelRows rows;
    if (!level_rows(bench, "", 1, kMostLines, rows, fault)) return false;
    if (rows.total == 0) {
        lines.add("The top level has " + count(all, "element") +
                  ", all of them resistors and capacitors of wires, as an extraction writes them.");
        return true;
    }
    lines.add("The top level has " + count(all, "element") +
              ". Those that are alike are in one row, {i} is their number:");
    lines.add(rows.rows);
    if (rows.total > rows.rows.size()) {
        lines.add("… and " + whole(rows.total - rows.rows.size()) +
                  " more (circuit_level with path \"\")");
    }
    return true;
}

string cells_text(std::vector<const Value*> cells) {
    if (cells.empty()) return "";
    std::stable_sort(cells.begin(), cells.end(), [](const Value* a, const Value* b) {
        return number_of((*a)["mosfets"]) > number_of((*b)["mosfets"]);
    });
    Lines lines;
    lines.add("Cells, by size" +
              (cells.size() > kMostLines ? ", the first " + std::to_string(kMostLines) : string()) +
              ":");
    for (size_t k = 0; k < cells.size() && k < kMostLines; ++k) {
        const Value& one = *cells[k];
        const std::uint64_t copies = number_of(one["copies"]);
        lines.add(text_of(one["cell"]) + ": " + count(number_of(one["mosfets"]), "transistor") +
                  ", " +
                  (copies == 0
                       ? "nothing uses it"
                       : "used " + count(copies, "time") + ", first at " + text_of(one["first"])));
    }
    return lines.text();
}

} // namespace

bool overview(Bench& bench, const Given&, string& text) {
    view::Navigator& in = bench.navigator();
    Value top, cells, found, content;
    if (!read_answer(in.children("", 2000), top, text) || !read_answer(in.cells(), cells, text) ||
        !read_answer(in.checks(""), found, text) || !read_answer(in.content(""), content, text)) {
        return false;
    }
    const std::vector<string> files = in.file_paths();
    std::vector<const Value*> own; // (without the devices of a PDK)
    for (const Value& cell : cells.elements()) {
        if (!cell.has("device")) own.push_back(&cell);
    }
    Texts models;
    for (const Value& row : content["rows"].elements()) {
        const string model = text_of(row["model"]);
        models.push_back(whole(number_of(row["count"])) + " " +
                         (model.empty() ? text_of(row["kind"]) : model));
    }
    Lines head, level, rest;
    head.add("Netlist: " + bench.file()).add(files_text(bench, files));
    head.add(count(number_of(top["mosfets"]), "transistor") + ", " + count(own.size(), "cell") +
             (models.empty() ? "" : ". Devices: " + first_of(models, 30)));
    if (!top_level(bench, top, level, text)) return false;
    rest.add(simulated(bench)).add(results(bench, files));
    rest.add("Checks: " + found_text(found));
    Texts parts = {head.text(), level.text()};
    if (!own.empty()) parts.push_back(cells_text(std::move(own)));
    parts.push_back(rest.text());
    text = joined(parts, "\n\n");
    return true;
}

} // namespace spice::agent
