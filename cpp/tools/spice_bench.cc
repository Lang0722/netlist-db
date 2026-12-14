// spice_bench [--threads N] [--repeat N] deck.sp [more files...]
//
// Parses a deck and prints how long it took and what it holds. For the
// comparison with the Rust parser, see NOTES.md ("Performance").
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include <sys/resource.h>

#include "spice/parser.h"
#include "tool_common.h"

namespace {

using namespace spice;

[[noreturn]] void exit_with_usage() {
    std::fputs("usage: spice_bench [--threads N] [--repeat N] deck.sp [more files...]\n", stderr);
    std::exit(2);
}

struct Counts {
    std::size_t elements = 0;
    std::size_t statements = 0; // the other records
    std::size_t subckts = 0;
    std::size_t diagnostics = 0;
};

void count(const Scope& scope, Counts& counts) {
    counts.elements += scope.resistors.size() + scope.capacitors.size() +
                       scope.inductors.size() + scope.voltage_sources.size() +
                       scope.current_sources.size() + scope.mosfets.size() + scope.bjts.size() +
                       scope.diodes.size() + scope.subckt_calls.size() +
                       scope.controlled_sources.size() + scope.mutual_inductors.size() +
                       scope.other_elements.size();
    counts.subckts += scope.subckts.size();
    counts.diagnostics += scope.diagnostics.size();
    counts.statements += scope.order.size();
    for (const Subckt& subckt : scope.subckts) count(subckt.body, counts);
}

} // namespace

int main(int argc, char** argv) {
    ParseOptions options;
    int repeat = 1;
    std::vector<std::string> paths;
    for (int k = 1; k < argc; ++k) {
        std::string_view arg = argv[k];
        if (arg == "--threads") {
            if (++k >= argc) exit_with_usage();
            options.threads = static_cast<unsigned>(std::atoi(argv[k]));
        } else if (arg == "--repeat") {
            if (++k >= argc) exit_with_usage();
            repeat = std::atoi(argv[k]);
        } else {
            paths.emplace_back(arg);
        }
    }
    if (paths.empty()) exit_with_usage();

    for (int run = 0; run < repeat; ++run) {
        auto start = std::chrono::steady_clock::now();
        Deck deck = parse_deck(paths, options);
        double seconds = seconds_since(start);

        Counts counts;
        std::size_t bytes = 0;
        for (const auto& file : deck.files) {
            count(file->root, counts);
            bytes += file->text.size();
        }
        counts.statements -= counts.elements;
        std::printf("parse %.3f s: %zu files, %.1f MB, %zu elements, %zu other records, "
                    "%zu subckts, %zu diagnostics\n",
                    seconds, deck.files.size(), static_cast<double>(bytes) / 1e6,
                    counts.elements, counts.statements, counts.subckts, counts.diagnostics);
    }
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
    std::printf("peak memory %.0f MB\n", static_cast<double>(usage.ru_maxrss) / 1024.0);
    return 0;
}
