// circuit-engine NETLIST < QUESTIONS
//
// Answers the circuit view: one question a line, its fields between tabs, and one JSON answer a line
// (navigator.h says what each one tells):
//
//     children<TAB>PATH              a level of the hierarchy; no path: the top level
//     net<TAB>PATH<TAB>NET<TAB>MOST  what is on a net of a level, through all levels
//     find<TAB>TEXT<TAB>MOST<TAB>PATH_OF_THE_OPEN_LEVEL
//     uses<TAB>DEFINITION<TAB>MOST   where a cell is used; its number is in `children`
//     checks
//     cells
//     files
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include "navigator.h"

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
    fields.resize(4);
    return fields;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const auto start = std::chrono::steady_clock::now();
    spice::query::LoadOptions options;
    options.path = argv[1];
    spice::query::LoadError error;
    const auto session = spice::query::Session::load(options, error);
    if (session == nullptr) return std::cerr << error.message << "\n", 1;
    const double loaded = ms_since(start);
    session->circuit();
    const double elaborated = ms_since(start);
    view::Navigator navigator(*session);
    std::fprintf(stderr, "load %.0f ms, elaborate %.0f ms, index %.0f ms; %zu cells\n", loaded,
                 elaborated - loaded, ms_since(start) - elaborated,
                 session->circuit().cells.size());
    std::string line;
    while (std::getline(std::cin, line)) {
        const std::vector<std::string> field = fields_of(line);
        const auto number = [&](std::size_t k) { return static_cast<std::size_t>(std::strtoull(field[k].c_str(), nullptr, 10)); };
        const std::string& question = field[0];
        const std::string answer = question == "children" ? navigator.children(field[1])
                                   : question == "net"    ? navigator.net(field[1], field[2], number(3))
                                   : question == "find"   ? navigator.find(field[1], number(2), field[3])
                                   : question == "uses"   ? navigator.uses(number(1), number(2))
                                   : question == "checks" ? navigator.checks()
                                   : question == "cells"  ? navigator.cells()
                                   : question == "files"  ? navigator.files()
                                                          : view::error_text("no such question");
        std::cout << answer << "\n" << std::flush;
    }
    return 0;
}
