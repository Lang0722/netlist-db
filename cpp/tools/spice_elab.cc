// spice_elab [--list | --nodes | --mosfets] [--subckt NAME] [--max-devices N]
//            deck.sp [more files...]
//
// Expands the hierarchy of a netlist and prints the circuit: how many
// instances, nodes and devices of each kind it has, then its problems.
//
//   --list     every device instead, one on a line: its kind, its path,
//              its nodes, its model, its values and its parameters
//   --nodes    every node instead: its number and its full name
//   --mosfets  every MOSFET instead: its path, L, W, NF and its model card
//              (the columns of `spice_models`, without the model name of
//              the line)
//
// The circuit is the one under the top level; with `--subckt NAME`, one
// instance of the subckt NAME with its default parameters.
//
// The circuit goes to stdout. The diagnostics of the netlist and the
// times go to stderr. The exit status is 1 when the netlist or the circuit
// has an error; 2 for a wrong command line.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "spice/circuit.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "text/number_text.h"
#include "tool_common.h"

namespace {

using spice::Circuit;
using std::string_view;

[[noreturn]] void exit_with_usage() {
    std::fprintf(stderr, "usage: spice_elab [--list | --nodes | --mosfets] [--subckt NAME] "
                         "[--max-devices N] deck.sp [more files...]\n");
    std::exit(2);
}

// The text waits here until `flush`: one write for many short lines
std::string g_out;

void flush() {
    std::fwrite(g_out.data(), 1, g_out.size(), stdout);
    std::fflush(stdout);
    g_out.clear();
}

void print(const std::string& text) {
    g_out += text;
    if (g_out.size() > (1u << 16)) flush();
}

std::string number(double x) { return spice::short_text(x); }

std::string model_name(const Circuit& circuit, spice::ModelId model) {
    if (model == spice::kNoId) return "-";
    return std::string(circuit.models[model].name()) + "#" + std::to_string(model);
}

std::string node_name(const Circuit& circuit, spice::NodeId node) {
    return node == spice::kNoId ? "-" : circuit.node_name(node);
}

// ` key=value` for each parameter of `params`
std::string params_text(const Circuit& circuit, spice::Slice params) {
    std::string text;
    for (const spice::Param* p = circuit.begin(params); p != circuit.end(params); ++p) {
        text.append(" ").append(p->name).append("=").append(number(p->value));
    }
    return text;
}

// One device of a list: `kind`, its path, `nodes`, `model`, `values`, then
// what every device has
void row(const Circuit& circuit, const spice::Device& device, string_view kind,
         const std::vector<spice::NodeId>& nodes, const std::string& model,
         const std::string& values) {
    std::string line(kind);
    line.append("\t").append(circuit.device_path(device)).append("\t");
    for (std::size_t k = 0; k < nodes.size(); ++k) {
        if (k > 0) line.append(" ");
        line.append(node_name(circuit, nodes[k]));
    }
    line.append("\t").append(model).append("\t").append(values);
    line.append("\tm=").append(number(device.m));
    line.append("\t").append(params_text(circuit, device.params)).append("\n");
    print(line);
}

template <class T>
void two_terminals(const Circuit& circuit, const std::vector<T>& list, string_view kind) {
    for (const T& d : list) {
        row(circuit, d, kind, {d.n1, d.n2}, model_name(circuit, d.model),
            d.has_value ? number(d.value) : "-");
    }
}

template <class T>
void sources(const Circuit& circuit, const std::vector<T>& list, string_view kind) {
    for (const T& d : list) {
        std::string values = "dc=" + number(d.dc);
        if (d.has_ac) values += " ac=" + number(d.ac_mag) + "," + number(d.ac_phase);
        if (!d.function.empty()) {
            values.append(" ").append(d.function).append("(").append(d.function_args).append(")");
        }
        row(circuit, d, kind, {d.n1, d.n2}, "-", values);
    }
}

const char* form_name(spice::ControlledSourceDevice::Form form) {
    switch (form) {
    case spice::ControlledSourceDevice::Form::Linear: return "linear";
    case spice::ControlledSourceDevice::Form::Poly: return "poly";
    case spice::ControlledSourceDevice::Form::Pwl: return "pwl";
    case spice::ControlledSourceDevice::Form::Behavioral: return "behavioral";
    }
    return "?";
}

void controlled_sources(const Circuit& circuit) {
    for (const spice::ControlledSourceDevice& d : circuit.controlled_sources) {
        std::string values = form_name(d.form);
        bool by_current = d.kind == 'F' || d.kind == 'H';
        std::vector<spice::NodeId> nodes{d.n1, d.n2};
        for (std::uint32_t k = 0; k < d.inputs.count; ++k) {
            if (by_current) {
                std::uint32_t source = circuit.control_sources[d.inputs.first + k];
                values += " by=";
                values += source == spice::kNoId
                              ? "-"
                              : circuit.device_path(circuit.voltage_sources[source]);
            } else {
                std::size_t pair = d.inputs.first + 2 * std::size_t{k};
                nodes.push_back(circuit.control_nodes[pair]);
                nodes.push_back(circuit.control_nodes[pair + 1]);
            }
        }
        for (std::uint32_t k = 0; k < d.values.count; ++k) {
            values += " " + number(circuit.values[d.values.first + k]);
        }
        row(circuit, d, std::string(1, d.kind), nodes, "-", values);
    }
}

void list_devices(const Circuit& circuit) {
    print("kind\tpath\tnodes\tmodel\tvalues\tm\tparameters\n");
    two_terminals(circuit, circuit.resistors, "R");
    two_terminals(circuit, circuit.capacitors, "C");
    two_terminals(circuit, circuit.inductors, "L");
    sources(circuit, circuit.voltage_sources, "V");
    sources(circuit, circuit.current_sources, "I");
    for (const spice::MosfetDevice& d : circuit.mosfets) {
        std::vector<spice::NodeId> nodes(d.nodes.begin(), d.nodes.begin() + d.node_count);
        row(circuit, d, "M", nodes, model_name(circuit, d.model),
            "l=" + number(d.l) + " w=" + number(d.w) + " nf=" + number(d.nf));
    }
    for (const spice::BjtDevice& d : circuit.bjts) {
        std::vector<spice::NodeId> nodes{d.collector, d.base, d.emitter};
        if (d.substrate != spice::kNoId) nodes.push_back(d.substrate);
        row(circuit, d, "Q", nodes, model_name(circuit, d.model), "");
    }
    for (const spice::DiodeDevice& d : circuit.diodes) {
        row(circuit, d, "D", {d.anode, d.cathode}, model_name(circuit, d.model), "");
    }
    controlled_sources(circuit);
    for (const spice::MutualInductorDevice& d : circuit.mutual_inductors) {
        auto inductor = [&](std::uint32_t at) {
            return at == spice::kNoId ? std::string("-")
                                      : circuit.device_path(circuit.inductors[at]);
        };
        row(circuit, d, "K", {}, "-",
            inductor(d.l1) + " " + inductor(d.l2) + " k=" + number(d.coupling));
    }
    for (const spice::OtherDevice& d : circuit.other_devices) {
        row(circuit, d, std::string(1, d.letter), {}, "-", "");
    }
    // The model cards in use, with their values
    for (std::size_t k = 0; k < circuit.models.size(); ++k) {
        const spice::ModelCard& card = circuit.models[k];
        print("model\t" + std::string(card.name()) + "#" + std::to_string(k) + "\t" +
              std::string(card.card->text((*card.card)->type_text)) + "\t" +
              params_text(circuit, card.params) + "\n");
    }
}

void list_nodes(const Circuit& circuit) {
    for (std::size_t k = 0; k < circuit.nodes.size(); ++k) {
        print(std::to_string(k) + "\t" + circuit.node_name(static_cast<spice::NodeId>(k)) + "\n");
    }
}

void list_mosfets(const Circuit& circuit) {
    print("path\tL\tW\tNF\tmodel\n");
    for (const spice::MosfetDevice& d : circuit.mosfets) {
        if (d.model == spice::kNoId) continue;
        print(circuit.device_path(d) + "\t" + number(d.l) + "\t" + number(d.w) + "\t" +
              spice::plain_text(d.nf) + "\t" + std::string(circuit.models[d.model].name()) + "\n");
    }
}

void summary(const Circuit& circuit) {
    auto count = [](const char* what, std::size_t n) {
        print(std::string(what) + "\t" + std::to_string(n) + "\n");
    };
    count("instances", circuit.instances.size());
    count("nodes", circuit.nodes.size());
    count("resistors", circuit.resistors.size());
    count("capacitors", circuit.capacitors.size());
    count("inductors", circuit.inductors.size());
    count("voltage sources", circuit.voltage_sources.size());
    count("current sources", circuit.current_sources.size());
    count("mosfets", circuit.mosfets.size());
    count("bjts", circuit.bjts.size());
    count("diodes", circuit.diodes.size());
    count("controlled sources", circuit.controlled_sources.size());
    count("mutual inductors", circuit.mutual_inductors.size());
    count("other devices", circuit.other_devices.size());
    count("model cards", circuit.models.size());
    print("temperature\t" + number(circuit.temperature) + "\n");
}

void problems(const Circuit& circuit) {
    for (const spice::ElabProblem& p : circuit.problems) {
        std::string line = p.is_error ? "error: " : "warning: ";
        if (!p.path.empty()) line.append(p.path).append(": ");
        print(line + p.message + "\n");
    }
    std::uint64_t all = circuit.errors + circuit.warnings;
    if (all > circuit.problems.size()) {
        print(std::to_string(all - circuit.problems.size()) + " more problem(s) not shown\n");
    }
    print("errors\t" + std::to_string(circuit.errors) + "\n");
    print("warnings\t" + std::to_string(circuit.warnings) + "\n");
}

} // namespace

int main(int argc, char** argv) {
    enum class Show { Summary, List, Nodes, Mosfets };
    Show show = Show::Summary;
    std::string subckt;
    spice::ElabOptions options;
    std::vector<std::string> files;
    for (int k = 1; k < argc; ++k) {
        std::string arg = argv[k];
        if (arg == "--list") {
            show = Show::List;
        } else if (arg == "--nodes") {
            show = Show::Nodes;
        } else if (arg == "--mosfets") {
            show = Show::Mosfets;
        } else if (arg == "--subckt") {
            if (++k >= argc) exit_with_usage();
            subckt = argv[k];
        } else if (arg == "--max-devices") {
            if (++k >= argc) exit_with_usage();
            options.max_devices = std::strtoull(argv[k], nullptr, 10);
        } else {
            files.push_back(arg);
        }
    }
    if (files.empty()) exit_with_usage();
    options.subckt = subckt;

    auto start = std::chrono::steady_clock::now();
    spice::Deck deck = spice::parse_deck(files);
    spice::Netlist netlist = spice::build_netlist(deck);
    double parsed_in = seconds_since(start);
    print_diagnostics(netlist);
    if (netlist.has_errors) {
        std::fprintf(stderr, "(the netlist has errors: see the messages above)\n");
    }

    start = std::chrono::steady_clock::now();
    Circuit circuit;
    if (!spice::elaborate(netlist, options, circuit)) {
        std::fprintf(stderr, "no subckt `%s` at the top level\n", subckt.c_str());
        return 1;
    }
    double elaborated_in = seconds_since(start);

    switch (show) {
    case Show::Summary: summary(circuit); break;
    case Show::List: list_devices(circuit); break;
    case Show::Nodes: list_nodes(circuit); break;
    case Show::Mosfets: list_mosfets(circuit); break;
    }
    if (show == Show::Summary || show == Show::List) problems(circuit);
    flush();
    for (const spice::FarRead& far : circuit.far_reads) {
        std::fprintf(stderr, "warning: %s\n", far.message().c_str());
    }
    std::fprintf(stderr, "%llu device(s), %zu node(s), %zu instance(s); parsed in %.2f s, "
                         "elaborated in %.2f s\n",
                 static_cast<unsigned long long>(circuit.device_count()), circuit.nodes.size(),
                 circuit.instances.size(), parsed_in, elaborated_in);
    return netlist.has_errors || circuit.errors > 0 ? 1 : 0;
}
