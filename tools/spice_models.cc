// spice_models [--summary] [--subckt NAME] deck.sp [more files...]
//
// Prints the model that HSPICE uses for each MOSFET of the circuit: its path,
// the model name on its line, L, W, NF and the model chosen.
//
//   --summary      how many MOSFETs use each model, instead
//   --subckt NAME  the MOSFETs of one instance of NAME with its defaults
//
// A library (no element lines at the top level) is shown subckt by subckt.
// Rows go to stdout. What is wrong with the deck goes to stderr, with the
// reason of each MOSFET without a model. Exit status: 1 when the netlist or
// the circuit has an error; 2 for a wrong command line.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "models/bin_rules.h"
#include "spice/circuit.h"
#include "spice/levels.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "text/chars.h"
#include "text/number_text.h"
#include "tool_common.h"

namespace {

using spice::Circuit;
using spice::Count;
using std::string_view;

constexpr const char* kNoModel = "error: no model";

[[noreturn]] void exit_with_usage() {
    std::fputs("usage: spice_models [--summary] [--subckt NAME] deck.sp [more files...]\n",
               stderr);
    std::exit(2);
}

struct Totals {
    Count mosfets = 0;
    Count without_model = 0;
    std::size_t errors = 0;
};

// The name on the line: for a bin `nch.3` it is `nch`.
string_view name_on_line(const spice::ModelCard& model) {
    string_view name = model.name;
    if (model.card != nullptr) spice::bin_base(model.name, name);
    return name;
}

void list(const Circuit& circuit, const std::string& prefix) {
    circuit.for_each_instance([&](const spice::Instance& x) {
        for (const spice::MosfetDevice& d : x.cell->mosfets) {
            const spice::ModelCard& model = circuit.models[d.model];
            std::string row = prefix + x.full_name(d.name()) + "\t";
            row.append(name_on_line(model)).append("\t");
            row += spice::short_text(d.l) + "\t" + spice::short_text(d.w) + "\t" +
                   spice::plain_text(d.nf) + "\t";
            row.append(model.card == nullptr ? kNoModel : model.name).append("\n");
            print(row);
        }
    });
}

// The MOSFETs of each model by its name; kNoModel for those without one
std::map<string_view, Count> count_by_model(const Circuit& circuit) {
    std::map<string_view, Count> counts;
    for (const spice::Cell& cell : circuit.cells) {
        for (const spice::MosfetDevice& d : cell.mosfets) {
            const spice::ModelCard& model = circuit.models[d.model];
            Count& count = counts[model.card == nullptr ? kNoModel : model.name];
            count = spice::add_counts(count, cell.copies);
        }
    }
    return counts;
}

void print_counts(const std::map<string_view, Count>& by_name, Count total,
                  const std::string& prefix) {
    std::vector<std::pair<string_view, Count>> rows(by_name.begin(), by_name.end());
    std::stable_sort(rows.begin(), rows.end(),
                     [](const auto& a, const auto& b) { return a.second > b.second; });
    for (const auto& [name, count] : rows) {
        char share[32];
        std::snprintf(share, sizeof share, "%.3f%%",
                      100.0 * static_cast<double>(count) / static_cast<double>(total));
        print(prefix + std::string(name) + "\t" + std::to_string(count) + "\t" + share + "\n");
    }
    print(prefix + "total\t" + std::to_string(total) + "\n");
}

// The MOSFETs of the circuit, or of one instance of `subckt`
void report(const spice::Netlist& netlist, string_view subckt, bool summary, Totals& totals) {
    spice::ElabOptions options;
    options.subckt = subckt;
    Circuit circuit;
    if (!spice::elaborate(netlist, options, circuit)) {
        std::fprintf(stderr, "no subckt `%s` at the top level\n", std::string(subckt).c_str());
        std::exit(1);
    }
    const std::string prefix = subckt.empty() ? "" : std::string(subckt) + ":";
    const std::map<string_view, Count> by_name = count_by_model(circuit);
    const Count total = circuit.count(&spice::Cell::mosfets);
    if (summary) {
        print_counts(by_name, total, prefix);
    } else {
        list(circuit, prefix);
    }
    const auto none = by_name.find(kNoModel);
    if (none != by_name.end()) totals.without_model += none->second;
    totals.mosfets = spice::add_counts(totals.mosfets, total);
    totals.errors += circuit.errors;
    for (const spice::ElabProblem& problem : circuit.problems) {
        std::fprintf(stderr, "%s\n", problem_text(problem).c_str());
    }
    print_far_reads(circuit);
}

// Notes on stderr the `parhier` rule, when the top-level `.option` lines do
// not say it in so many words.
void parhier_note(const spice::Netlist& netlist) {
    bool local = spice::top_level(netlist).scope.parhier() == spice::ParHier::Local;
    const spice::Item<spice::Option>* parhier = nullptr;
    for (const auto& option : netlist.top.options) {
        if (spice::equals_ignore_case(option.text(option->name), "parhier")) parhier = &option;
    }
    if (parhier == nullptr && !local) {
        std::fprintf(stderr,
                     "(no `.option parhier` in the netlist: parhier=global, HSPICE's default)\n");
    } else if (parhier != nullptr && !(*parhier)->value.is_set() && local) {
        std::fprintf(stderr,
                     "(`.option parhier` with no value: parhier=local, as HSPICE reads it)\n");
    }
}

} // namespace

int main(int argc, char** argv) {
    bool summary = false;
    std::string subckt;
    std::vector<std::string> files;
    for (int k = 1; k < argc; ++k) {
        std::string arg = argv[k];
        if (arg == "--summary") {
            summary = true;
        } else if (arg == "--subckt") {
            if (++k >= argc) exit_with_usage();
            subckt = argv[k];
        } else if (argv[k][0] == '-') {
            exit_with_usage();
        } else {
            files.push_back(arg);
        }
    }
    if (files.empty()) exit_with_usage();

    auto start = std::chrono::steady_clock::now();
    spice::Deck deck = spice::parse_deck(files);
    spice::Netlist netlist = spice::build_netlist(deck);
    double parsed_in = seconds_since(start);
    print_diagnostics(netlist);
    parhier_note(netlist);

    start = std::chrono::steady_clock::now();
    // The header waits for `flush`: an unknown `--subckt` name prints nothing
    // on stdout.
    print(summary ? "model\tMOSFETs\tshare\n" : "path\tmodel name\tL\tW\tNF\tmodel\n");
    Totals totals;
    if (!subckt.empty() || !spice::is_library(netlist.top)) {
        report(netlist, subckt, summary, totals);
    } else {
        // A library: each subckt, with its default parameters.
        for (const spice::SubcktDef& def : netlist.top.subckts) {
            report(netlist, def.name(), summary, totals);
        }
    }
    flush();
    std::fprintf(stderr,
                 "%s MOSFET(s), %s without a model; parsed in %.2f s, models chosen in %.2f s\n",
                 std::to_string(totals.mosfets).c_str(),
                 std::to_string(totals.without_model).c_str(), parsed_in, seconds_since(start));
    return netlist.has_errors || totals.errors > 0 ? 1 : 0;
}
