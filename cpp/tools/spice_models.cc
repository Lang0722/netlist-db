// spice_models [--summary] [--subckt NAME] deck.sp [more files...]
//
// Prints the model that HSPICE uses for every MOSFET of a netlist: one line
// for each transistor, with its instance path, the model name on its line,
// its L and W (with every parameter computed), and the model chosen (the
// bin `name.N` of a binned library), or why none could be chosen.
//
// With `--summary`, prints instead how many MOSFETs use each model.
//
// The MOSFETs are those of the circuit under the top level; with
// `--subckt NAME`, those of an instance of the subckt NAME with its default
// parameters. A netlist without element lines at the top level (a library)
// is shown subckt by subckt.
//
// The rows go to stdout, and they are the rows of the Rust example
// `model_select`: `tests/parity.py` compares the two. The diagnostics of
// the netlist and the notes go to stderr. The exit status is 1 when the
// netlist has an error, a MOSFET has no model or a line hides MOSFETs; 2
// for a wrong command line.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "spice/levels.h"
#include "spice/models.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace {

using std::string_view;

[[noreturn]] void exit_with_usage() {
    std::fprintf(stderr, "usage: spice_models [--summary] [--subckt NAME] deck.sp [more files...]\n");
    std::exit(2);
}

// How many rows of each kind the tool wrote
struct Totals {
    std::uint64_t mosfets = 0; // the MOSFETs
    std::uint64_t chosen = 0;  // those with a model
    std::uint64_t hiding = 0;  // the X lines and `.if` blocks that hide MOSFETs
};

// The rows wait here until `flush`, so that a `--subckt` name that does not
// exist prints nothing on stdout, not even the header (as the Rust tool).
std::string g_rows;

void flush() {
    std::fwrite(g_rows.data(), 1, g_rows.size(), stdout);
    std::fflush(stdout);
    g_rows.clear();
}

void print(const std::string& text) {
    g_rows += text;
    if (g_rows.size() > (1u << 16)) flush();
}

std::string percent(std::uint64_t n, std::uint64_t total) {
    char text[64];
    double share = 100.0 * static_cast<double>(n) / static_cast<double>(total == 0 ? 1 : total);
    std::snprintf(text, sizeof text, "%.3f%%", share);
    return text;
}

// The rows of the MOSFETs of `netlist`, or of its subckt `subckt`: listed,
// or counted (`summary`). `prefix` starts each row.
void report(const spice::Netlist& netlist, string_view subckt, bool summary, Totals& totals) {
    std::string prefix = subckt.empty() ? "" : std::string(subckt) + ":";
    std::vector<spice::FarRead> far_reads;
    bool found = true;
    if (summary) {
        spice::ModelUsage usage;
        found = spice::model_usage(netlist, subckt, usage);
        for (const auto& use : usage.models) {
            print(prefix + std::string(use.model->text((*use.model)->name)) + "\t" +
                  std::to_string(use.mosfets) + "\t" + percent(use.mosfets, usage.mosfets) + "\n");
            totals.chosen += use.mosfets;
        }
        for (const auto& failure : usage.errors) {
            // (an X line or an `.if` block is not a share of the MOSFETs)
            bool is_mosfet = failure.error.is_mosfet();
            print(prefix + "error: " + failure.error.message() + "\t" +
                  std::to_string(failure.count) + "\t" +
                  (is_mosfet ? percent(failure.count, usage.mosfets) : "-") + "\te.g. " +
                  failure.path + "\n");
            if (!is_mosfet) totals.hiding += failure.count;
        }
        if (found) print(prefix + "total\t" + std::to_string(usage.mosfets) + "\n");
        totals.mosfets += usage.mosfets;
        far_reads = std::move(usage.far_reads);
    } else {
        std::string line;
        auto row = [&](const spice::MosfetRow& m) {
            line.assign(prefix).append(m.path).append("\t").append(m.model_name).append("\t");
            if (m.ok) {
                const spice::Selection& s = m.selection;
                line.append(spice::short_text(s.l)).append("\t");
                line.append(spice::short_text(s.w)).append("\t");
                line.append(spice::plain_text(s.nf)).append("\t").append(s.model_name());
            } else {
                line.append("\t\t\terror: ").append(m.error.message());
            }
            line.append("\n");
            print(line);
            // (a row that stands for a line that hides MOSFETs is not one)
            if (!m.ok && !m.error.is_mosfet()) {
                totals.hiding += 1;
            } else {
                totals.mosfets += 1;
                totals.chosen += m.ok ? 1 : 0;
            }
        };
        found = spice::for_each_mosfet_model(netlist, subckt, row, &far_reads);
    }
    if (!found) {
        std::fprintf(stderr, "no subckt `%.*s` at the top level\n", static_cast<int>(subckt.size()),
                     subckt.data());
        std::exit(1);
    }
    for (const spice::FarRead& far : far_reads) {
        std::fprintf(stderr, "warning: %s%s\n", prefix.c_str(), far.message().c_str());
    }
}

// Notes on stderr which `parhier` rule the selector follows, when the
// netlist does not say it in so many words. (The notes look at the `.option`
// lines of the top level only.)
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

// The diagnostics of the netlist on stderr, at most 100 for each file.
void print_diagnostics(const spice::Netlist& netlist) {
    constexpr std::size_t kMaxPerFile = 100;
    std::vector<std::pair<const spice::SourceFile*, std::size_t>> counts;
    for (const spice::NetlistDiagnostic& d : netlist.diagnostics) {
        std::size_t* count = nullptr;
        for (auto& entry : counts) {
            if (entry.first == d.file) count = &entry.second;
        }
        if (count == nullptr) {
            counts.emplace_back(d.file, 0);
            count = &counts.back().second;
        }
        if (++*count > kMaxPerFile) continue;
        const char* label = d.diagnostic.is_warning() ? "warning" : "error";
        std::fprintf(stderr, "%s: %s:%u: %s\n", label, d.file->path.c_str(), d.diagnostic.pos.line,
                     d.diagnostic.message.c_str());
    }
    for (const auto& entry : counts) {
        if (entry.second <= kMaxPerFile) continue;
        std::fprintf(stderr, "%s: %zu more diagnostic(s) not shown; at most %zu are shown per file\n",
                     entry.first->path.c_str(), entry.second - kMaxPerFile, kMaxPerFile);
    }
}

double seconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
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
    if (netlist.has_errors) {
        std::fprintf(stderr, "(the netlist has errors: see the messages above)\n");
    }
    parhier_note(netlist);

    start = std::chrono::steady_clock::now();
    print(summary ? "model\tMOSFETs\tshare\n" : "path\tmodel name\tL\tW\tNF\tmodel\n");
    Totals totals;
    if (!subckt.empty() || !spice::is_library(netlist.top)) {
        report(netlist, subckt, summary, totals);
    } else {
        // a library: each subckt, with its default parameters
        for (const spice::SubcktDef& def : netlist.top.subckts) {
            report(netlist, def.name(), summary, totals);
        }
    }
    flush();
    if (totals.hiding > 0) {
        std::fprintf(stderr,
                     "error: %llu X line(s) or `.if` block(s) have no definition or cannot be "
                     "followed, so the count can be too low\n",
                     static_cast<unsigned long long>(totals.hiding));
    }
    std::fprintf(stderr,
                 "%llu MOSFET(s), a model chosen for %llu; parsed in %.2f s, models chosen in %.2f s\n",
                 static_cast<unsigned long long>(totals.mosfets),
                 static_cast<unsigned long long>(totals.chosen), parsed_in, seconds_since(start));
    bool failed = netlist.has_errors || totals.hiding > 0 || totals.chosen != totals.mosfets;
    return failed ? 1 : 0;
}
