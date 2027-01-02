// `circuit_save_cell`: a cell, with all that it needs, in a file of its own, and how a testbench
// takes it from there.
#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

#include "agent/answers.h"
#include "agent/lines.h"
#include "deck/paths.h"
#include "scan/number.h"
#include "text/chars.h"
#include "view/cell_file.h"

namespace spice::agent {

using std::size_t;
using std::string;
using std::string_view;

namespace {

constexpr size_t kLongLine = 100;
constexpr size_t kMostNames = 40;

// As many digits as it takes: `code=1048575` is another code than 1.04858meg, and a simulator that
// multiplies gets less than 1013 out of 1.013k
string exact(double x) {
    string text = si(x);
    const bool is_whole = x == std::floor(x);
    ScannedNumber number;
    if (scan_number(text, number) && std::fabs(number.value - x) <= 1e-12 * std::fabs(x) &&
        !(is_whole && text.find('.') != string::npos)) {
        return text;
    }
    return plain(x, is_whole ? 17 : 12);
}

// A statement of a netlist: when a line gets long, it goes on behind a +
string statement(const Texts& words) {
    string text;
    size_t line = 0; // where the last one begins
    for (const string& word : words) {
        if (!text.empty() && text.size() - line + word.size() > kLongLine) {
            text += '\n';
            line = text.size();
            text += '+';
        }
        text += (text.empty() ? "" : " ") + word;
    }
    return text;
}

// The saved cells: a level of the circuit for each, and what its line needs in the testbench
struct Saved {
    std::vector<Value> levels; // answers to `children`
    Value did;                 // an answer of view::write_cell
    bool is_one() const { return levels.size() == 1; }
    string name(size_t k) const { return is_one() ? "xdut" : "xdut" + std::to_string(k + 1); }
};

string instance_line(const Saved& saved, size_t k) {
    const Value& own = saved.did["instances"][k];
    Texts words = {saved.name(k)};
    for (const Value& port : saved.levels[k]["ports"].elements()) words.push_back(text_of(port[0]));
    words.push_back(text_of(own["cell"]));
    for (const Value& one : own["params"].elements()) {
        words.push_back(text_of(one["name"]) + "=" +
                        (one.has("value") ? exact(real_of(one["value"])) : text_of(one["text"])));
    }
    return statement(words);
}

// What the ports are on in the circuit, with the voltages there
string ports_line(const Saved& saved, size_t k) {
    const Value& level = saved.levels[k];
    const std::vector<Value>& ports = level["ports"].elements();
    if (ports.empty()) return "";
    Texts all;
    for (const Value& port : ports) {
        const string name = text_of(port[0]), net = text_of(port[1]);
        const Value& volts = level["volts"][name];
        all.push_back(
            name + (net.empty() ? "" : " = " + net) +
            in_brackets({text_of(port[2]), volts.is_null() ? "" : si(real_of(volts), 4) + " V"}));
    }
    const string path = text_of(level["path"]);
    return (saved.is_one() ? "Its ports" : "The ports of " + saved.name(k)) +
           (path == text_of(level["top"])
                ? ""
                : ", and what they are on in the circuit (" + path + ")") +
           ": " + joined(all);
}

Texts texts_of(const Value& list) {
    Texts all;
    for (const Value& one : list.elements()) all.push_back(text_of(one));
    return all;
}

// The parameters that are not the same number in each run
string names_of(const Saved& saved, const char* which) {
    Texts names;
    for (const Value& own : saved.did["instances"].elements()) {
        for (const Value& one : own["params"].elements()) {
            const string name = text_of(one["name"]);
            if (is_yes(one[which]) && std::find(names.begin(), names.end(), name) == names.end()) {
                names.push_back(name);
            }
        }
    }
    return joined(names);
}

string first_line(const Saved& saved, const string& file, const Texts& cells) {
    const bool is_one = cells.size() == 1;
    const std::uint64_t others = number_of(saved.did["cells"]);
    string text = file + " has the " + (is_one ? "cell " : "cells ") + joined(cells);
    if (others > 0) {
        text += ", " + count(others, "cell") + " that " + (is_one ? "it uses" : "they use") +
                " and what they need";
    } else {
        text += string(" and what ") + (is_one ? "it needs" : "they need");
    }
    text += ", in " + count(number_of(saved.did["lines"]), "line") + ".";
    if (is_yes(saved.did["replaced"])) {
        text += " It took the place of the one that this tool had written there.";
    }
    return text + " A testbench in the same folder takes it so:";
}

} // namespace

bool save_cell(Bench& bench, const Given& given, string& text) {
    const string file = bench.whole_path(*given.text("file"));
    view::Navigator& in = bench.navigator();
    Saved saved;
    std::vector<string> paths;
    const auto take = [&](const string* name) {
        string path;
        Value level;
        if (!bench.find_level(name, path, text) || !read_answer(in.children(path), level, text)) {
            return false;
        }
        paths.push_back(text_of(level["path"]));
        saved.levels.push_back(std::move(level));
        return true;
    };
    if (const Texts* cells = given.texts("cells")) {
        for (const string& cell : *cells) {
            if (!take(&cell)) return false;
        }
    } else if (bench.level().empty()) {
        text = "No cell is open: name the one to save in cells.";
        return false;
    } else if (!take(nullptr)) {
        return false;
    }
    Value simulation;
    if (!read_answer(view::write_cell(in, paths, file), saved.did, text) ||
        !read_answer(in.simulation(), simulation, text)) {
        return false;
    }
    Texts cells, temperatures, globals;
    for (const Value& own : saved.did["instances"].elements()) {
        const string cell = text_of(own["cell"]);
        if (std::find(cells.begin(), cells.end(), cell) == cells.end()) cells.push_back(cell);
    }
    for (const Value& one : simulation["temperatures"].elements()) {
        temperatures.push_back(plain(real_of(one), 6));
    }
    for (const string& net : texts_of(saved.levels.front()["globals"])) {
        if (!is_ground_name(net)) globals.push_back(net);
    }
    const auto add_names = [](Lines& lines, const char* words, const Texts& names) {
        if (!names.empty()) lines.add(words + first_of(names, kMostNames));
    };
    Lines lines;
    lines.add(first_line(saved, bench.file_name(file), cells));
    lines.add(".include '" + string(spice::file_name(file)) + "'");
    for (size_t k = 0; k < saved.levels.size(); ++k) lines.add(instance_line(saved, k));
    if (const string warm = names_of(saved, "warm"); !warm.empty()) {
        lines.add("With another temperature the netlist gives " + warm +
                  " another value than this one.");
    }
    if (const string random = names_of(saved, "random"); !random.empty()) {
        lines.add("In a Monte Carlo analysis the netlist gives " + random +
                  " a random value in each run. This one is the nominal value.");
    }
    add_names(lines, "It includes: ", texts_of(saved.did["included"]));
    add_names(lines,
              "It uses what the netlist does not show here, so the simulator has to find it: ",
              texts_of(saved.did["missing"]));
    add_names(lines, "Commands of the netlist that are not in it: ", texts_of(saved.did["left"]));
    for (size_t k = 0; k < saved.levels.size(); ++k) lines.add(ports_line(saved, k));
    add_names(lines,
              cells.size() == 1
                  ? "Nets of all levels, which need a source in the testbench if the cell uses "
                    "them: "
                  : "Nets of all levels, which need a source in the testbench if the cells use "
                    "them: ",
              globals);
    lines.add("Not in it, as the testbench decides on them: sources, loads and analyses of the "
              "netlist, its temperature" +
              (temperatures.empty() ? "" : " (" + joined(temperatures) + " °C)") +
              ", initial conditions, and the options that say what is written (post, psf, probe).");
    text = lines.text();
    return true;
}

} // namespace spice::agent
