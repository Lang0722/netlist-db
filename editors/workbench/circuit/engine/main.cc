// circuit-engine [--text PATH TEXT]... NETLIST [FILE...] < QUESTIONS
//
// The files have cells or models that the netlist uses and does not hold (load.h). `--text`: the file PATH is read as if it had
// the text of the file TEXT.
//
// Answers the circuit view: one question a line, its fields between tabs, and one JSON answer a line
// (navigator.h says what each one tells):
//
//     children<TAB>PATH              a level of the hierarchy; no path: the top level
//     element<TAB>PATH<TAB>NAME      one element of a level: `children` leaves most of them out of a very large one
//     around<TAB>PATH<TAB>MOST<TAB>NAME...<TAB><TAB>NET...   some elements and nets of a level: what the elements share, what
//                                    leads out of them, and what else is on these nets
//     net<TAB>PATH<TAB>NET<TAB>MOST  what is on a net of a level, through all levels
//     find<TAB>TEXT<TAB>MOST<TAB>PATH_OF_THE_OPEN_LEVEL
//     uses<TAB>DEFINITION<TAB>MOST   where a cell is used; its number is in `children`
//     cell<TAB>NAME<TAB>FILE<TAB>LINE<TAB>PATH_OF_THE_OPEN_LEVEL<TAB>ELEMENT   where to see a cell of the text. No name: the element
//                                    of this line. ELEMENT: its name, if the text has changes that are not saved
//     devices<TAB>PATH<TAB>MOST<TAB>FROM   the devices in a level and below it, with their values, behind the first FROM
//     content<TAB>PATH               how many devices of each model that are
//     simulation
//     checks<TAB>PATH                those in a level and below it; no path: all
//     cells
//     ports                          those of each cell
//     files
//     write<TAB>FILE<TAB>PATH...     writes the cells of these levels, with all that they need, as a netlist of its own (cell_file.h)
//     results<TAB>FILE               the operating points in a listing of HSPICE (results.h); without a file: none any more
//     point<TAB>NUMBER               opens another one of them
//     compare<TAB>FILE               what is different from an earlier version of the netlist (changes.h); without a file: none any more
//     before<TAB>PATH<TAB>TEXT...    the same, when files of the netlist had these texts in that version
//     was<TAB>QUESTION               the answer of that earlier version
//     propose<TAB>PATH<TAB>TEXT...   what would be different with these texts in place of files of the netlist, as many as
//                                    there are; without one: nothing is proposed any more
//     would<TAB>QUESTION             the answer of the netlist with these texts
//     since<TAB>PATH<TAB>TEXT...     what has changed since files of the netlist had these texts; none of it is kept
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "view/cell_file.h"
#include "view/changes.h"
#include "view/load.h"
#include "view/navigator.h"

namespace view = spice::view;

namespace {

double ms_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
        .count();
}

std::vector<std::string> fields_of(const std::string& line) {
    std::vector<std::string> fields;
    for (std::size_t start = 0; start <= line.size();) {
        const std::size_t end = std::min(line.find('\t', start), line.size());
        fields.push_back(line.substr(start, end - start));
        start = end + 1;
    }
    fields.resize(std::max<std::size_t>(fields.size(), 6));
    return fields;
}

// The pairs PATH TEXT behind a question
view::Texts texts_of(const std::vector<std::string>& field) {
    view::Texts texts;
    for (std::size_t k = 1; k + 1 < field.size(); k += 2) if (!field[k].empty()) texts.push_back({field[k], field[k + 1]});
    return texts;
}

// Those behind the first field of a question. An empty one is the top level, but fields that nobody wrote are empty, too
std::vector<std::string> paths_of(const std::vector<std::string>& field) {
    std::vector<std::string> paths(field.begin() + 2, field.end());
    while (paths.size() > 1 && paths.back().empty()) paths.pop_back();
    return paths;
}

// A loaded netlist
struct Version {
    std::unique_ptr<spice::query::Session> session;
    std::unique_ptr<view::Navigator> navigator;
};

Version read(const std::vector<std::string>& files, const view::Texts& texts, std::string& fault) {
    const auto start = std::chrono::steady_clock::now();
    spice::query::LoadError error;
    spice::query::LoadOptions options;
    options.path = files.front();
    options.stand_ins = texts;
    Version one{view::load(std::move(options), {files.begin() + 1, files.end()}, error), nullptr};
    if (one.session == nullptr) return fault = error.message, std::move(one);
    const double loaded = ms_since(start);
    one.session->circuit();
    const double elaborated = ms_since(start);
    one.navigator = std::make_unique<view::Navigator>(*one.session);
    std::fprintf(stderr, "load %.0f ms, elaborate %.0f ms, index %.0f ms; %zu cells\n", loaded,
                 elaborated - loaded, ms_since(start) - elaborated,
                 one.session->circuit().cells.size());
    return one;
}

std::string answer(view::Navigator& of, const std::vector<std::string>& field) {
    const auto number = [&](std::size_t k) { return static_cast<std::size_t>(std::strtoull(field[k].c_str(), nullptr, 10)); };
    const std::string& question = field[0];
    return question == "children"   ? of.children(field[1])
           : question == "element"  ? of.element(field[1], field[2])
           : question == "around"   ? of.around(field[1], number(2), {field.begin() + 3, field.end()})
           : question == "net"      ? of.net(field[1], field[2], number(3))
           : question == "find"     ? of.find(field[1], number(2), field[3])
           : question == "uses"     ? of.uses(number(1), number(2))
           : question == "cell"     ? of.cell(field[1], field[2], static_cast<std::uint32_t>(number(3)), field[4], field[5])
           : question == "devices"  ? of.devices(field[1], number(2), number(3))
           : question == "content"  ? of.content(field[1])
           : question == "simulation" ? of.simulation()
           : question == "checks"   ? of.checks(field[1])
           : question == "cells"    ? of.cells()
           : question == "ports"    ? of.ports()
           : question == "files"    ? of.files()
           : question == "write"    ? view::write_cell(of, paths_of(field), field[1])
           : question == "results"  ? of.results(field[1])
           : question == "point"    ? of.point(number(1))
                                    : view::error_text("no such question");
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::string> files{argv + 1, argv + argc};
    view::Texts texts;
    for (; files.size() > 3 && files[0] == "--text"; files.erase(files.begin(), files.begin() + 3)) texts.push_back({files[1], files[2]});
    if (files.empty()) return 2;
    std::string fault;
    const Version now = read(files, texts, fault);
    if (now.navigator == nullptr) return std::cerr << fault << "\n", 1;
    Version was, would; // the one that is compared with it, and the one that is proposed
    std::string line;
    while (std::getline(std::cin, line)) {
        std::vector<std::string> field = fields_of(line);
        const auto other = [&](const Version& one, const char* none) {
            field.erase(field.begin());
            field.emplace_back();
            return one.navigator == nullptr ? view::error_text(none) : answer(*one.navigator, field);
        };
        std::string text;
        if (field[0] == "compare" || field[0] == "before") {
            const bool is_file = field[0] == "compare";
            std::vector<std::string> earlier = files; // (the further files are for both)
            if (is_file) earlier.front() = field[1];
            was = {};
            if (!field[1].empty()) was = read(earlier, is_file ? texts : texts_of(field), fault);
            text = field[1].empty() ? "{}" : was.navigator == nullptr ? view::error_text(fault) : view::changes(*was.navigator, *now.navigator, is_file ? view::Texts{} : texts_of(field));
        } else if (field[0] == "propose") {
            const view::Texts proposed = texts_of(field);
            would = {};
            if (!proposed.empty()) would = read(files, proposed, fault);
            text = proposed.empty() ? "{}" : would.navigator == nullptr ? view::error_text(fault) : view::changes(*now.navigator, *would.navigator, proposed);
        } else if (field[0] == "since") {
            const view::Texts had = texts_of(field);
            const Version earlier = read(files, had, fault);
            text = earlier.navigator == nullptr ? view::error_text(fault) : view::changes(*earlier.navigator, *now.navigator, had);
        } else if (field[0] == "was") {
            text = other(was, "no other version is open");
        } else if (field[0] == "would") {
            text = other(would, "nothing is proposed");
        } else {
            text = answer(*now.navigator, field);
        }
        std::cout << text << "\n" << std::flush;
    }
    return 0;
}
