// spice_elab [--list | --nodes | --node NAME | --mosfets] [--subckt NAME]
//            [--temp T] [--at K:P[,P]] [--no-share] deck.sp [more files...]
//
// Expands the hierarchy of a netlist and prints the circuit: its counts of
// cells, instances, nodes and devices, then its problems.
//
//   --list         every device instead, instance by instance: kind, path,
//                  nodes, model, values, parameters (`name=number`, or
//                  `name={expression}` for one that only a simulation knows);
//                  then the models, the voltages of `.ic` and `.nodeset`, the
//                  temperatures, the analyses with the points of their loops,
//                  and what the output lines and the measures read
//   --nodes        every node instead: its number and full name
//   --node NAME    the node with this full name instead, then each pin on it: the
//                  path of the device and the number of the pin, from 1
//   --mosfets      every MOSFET instead: path, L, W, NF, model card
//   --subckt NAME  one instance of NAME with its defaults
//   --temp T       at the temperature T, in degrees Celsius
//   --at K:P,P     at one point of a sweep: the point P of each loop of the
//                  analysis K, both from 0 and in the order of `--list`;
//                  `0:-,2` for the outer loop alone
//   --no-share     a cell for each instance: the same circuit, to check the
//                  cells against (tests/fuzz.py cells)
//
// The circuit goes to stdout, diagnostics and times to stderr. Exit status:
// 1 when the netlist or the circuit has an error, or no node the name asked for;
// 2 for a wrong command line.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "spice/circuit.h"
#include "spice/circuit_index.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "text/number_text.h"
#include "tool_common.h"

namespace {

using spice::Circuit;
using spice::Instance;
using std::string_view;

[[noreturn]] void exit_with_usage() {
    std::fprintf(stderr, "usage: spice_elab [--list | --nodes | --node NAME | --mosfets] "
                         "[--subckt NAME] [--temp T] [--at K:P[,P]] [--no-share] deck.sp "
                         "[more files...]\n");
    std::exit(2);
}

std::string number(double x) { return spice::short_text(x); }

std::string model_name(const Circuit& circuit, spice::ModelId model) {
    if (model == spice::kNoId) return "-";
    return std::string(circuit.models[model].name) + "#" + std::to_string(model);
}

// ` key=value` for each parameter.
std::string params_text(const std::vector<spice::Param>& params) {
    std::string text;
    for (const spice::Param& p : params) {
        text.append(" ").append(p.name).append("=").append(number(p.value));
    }
    return text;
}

// The rows of the devices of one instance
class Lister {
  public:
    Lister(const Circuit& circuit, const Instance& instance)
        : circuit_(circuit), instance_(instance) {}

    void print_all() const {
        const spice::Cell& cell = *instance_.cell;
        for (const spice::PassiveDevice& d : cell.resistors) passive("R", d);
        for (const spice::PassiveDevice& d : cell.capacitors) passive("C", d);
        for (const spice::PassiveDevice& d : cell.inductors) passive("L", d);
        for (const spice::SourceDevice& d : cell.voltage_sources) source("V", d);
        for (const spice::SourceDevice& d : cell.current_sources) source("I", d);
        for (const spice::MosfetDevice& d : cell.mosfets) {
            row("M", d, "l=" + number(d.l) + " w=" + number(d.w) + " nf=" + number(d.nf));
        }
        for (const spice::Device& d : cell.bjts) row("Q", d, "");
        for (const spice::Device& d : cell.diodes) row("D", d, "");
        for (const spice::ControlledSourceDevice& d : cell.controlled_sources) controlled(d);
        for (const spice::MutualInductorDevice& d : cell.mutual_inductors) {
            row("K", d,
                inductor_name(d.l1) + " " + inductor_name(d.l2) + " k=" + number(d.coupling));
        }
        for (const spice::Device& d : cell.other_devices) {
            row(string_view(&d.line->other_element().letter, 1), d, "");
        }
        for (const spice::Device& d : cell.black_boxes) row("X", d, "");
    }

  private:
    void row(string_view kind, const spice::Device& d, const std::string& values) const {
        std::string line(kind);
        line.append("\t").append(instance_.full_name(d.name())).append("\t");
        for (std::size_t k = 0; k < d.nodes.size(); ++k) {
            if (k > 0) line.append(" ");
            line.append(circuit_.node_name(circuit_.node(instance_, d.nodes[k])));
        }
        line.append("\t").append(model_name(circuit_, d.model)).append("\t").append(values);
        line.append("\tm=").append(number(instance_.m * d.m));
        line.append("\t").append(params_text(d.params));
        for (const spice::Expression& e : d.expressions) {
            line.append(" ").append(e.name).append("={").append(e.text).append("}");
        }
        line.append("\n");
        print(line);
    }

    void passive(string_view kind, const spice::PassiveDevice& d) const {
        row(kind, d, d.has_value ? number(d.value) : "-");
    }

    void source(string_view kind, const spice::SourceDevice& d) const {
        const bool at_t0 = !d.has_dc && !d.function.empty();
        std::string values = (at_t0 ? "dc(t=0)=" : "dc=") + number(d.dc);
        if (d.has_ac) values += " ac=" + number(d.ac_mag) + "," + number(d.ac_phase);
        if (!d.function.empty()) {
            values.append(" ").append(d.function).append("(");
            for (std::size_t k = 0; k < d.function_values.size(); ++k) {
                values += (k == 0 ? "" : " ") + number(d.function_values[k]);
            }
            values += ")";
        }
        row(kind, d, values);
    }

    void controlled(const spice::ControlledSourceDevice& d) const {
        std::string values = form_name(d.form);
        for (std::uint32_t source : d.sources) {
            values += " by=" + source_name(source);
        }
        for (double value : d.values) values += " " + number(value);
        row(string_view(&d.kind, 1), d, values);
    }

    std::string source_name(std::uint32_t place) const {
        if (place == spice::kNoId) return "-";
        return instance_.full_name(instance_.cell->voltage_sources[place].name());
    }
    std::string inductor_name(spice::FlatInductor place) const {
        if (place == spice::kNoInductor) return "-";
        return circuit_.inductor_name(instance_.first_inductor + place);
    }

    const Circuit& circuit_;
    const Instance& instance_;
};

void print_temperatures(const Circuit& circuit) {
    std::string all;
    for (double t : circuit.temperatures) all += "\t" + number(t);
    print("temperature" + all + "\n");
    print("nominal temperature\t" + number(circuit.nominal_temperature) + "\n");
}

// `parameter w`, `source X1.V1`, `temperature`, ...
std::string variable_text(const spice::LoopVariable& v) {
    using Kind = spice::LoopVariable::Kind;
    std::string text = kind_name(v.kind);
    if (v.kind == Kind::Parameter) text += " " + std::string(v.name);
    if (v.kind == Kind::Source) text += " " + v.source_path();
    return text;
}

// The type of the loop, what it changes, its number of points, and the first of them. With more
// variables the values of a point are joined: `1e0,2.5e1`
void print_loop(const spice::Loop& loop) {
    constexpr spice::Count kShown = 100;
    std::string row = std::string("loop\t") + kind_name(loop.line->kind) + "\t";
    for (const spice::LoopVariable& v : loop.variables) {
        row += (&v == loop.variables.data() ? "" : ", ") + variable_text(v);
    }
    row += "\t" + std::to_string(loop.points) + "\t";
    for (spice::Count point = 0; point < loop.points && point < kShown; ++point) {
        if (point > 0) row += " ";
        for (std::size_t k = 0; k < loop.variables.size(); ++k) {
            row += (k == 0 ? "" : ",") + number(loop.value(point, k));
        }
    }
    if (loop.points > kShown) row += " ... " + number(loop.value(loop.points - 1));
    print(row + "\n");
}

void print_analyses(const Circuit& circuit) {
    for (const spice::AnalysisPlan& plan : circuit.analyses) {
        const spice::Analysis& line = **plan.line;
        std::string row = "analysis\t" + std::string(plan.line->text(line.name));
        for (double time : plan.times) row += "\t" + number(time);
        for (const spice::AnalysisPlan::Interval& i : plan.intervals) {
            row += "\t" + number(i.step) + ".." + number(i.stop);
        }
        if (plan.start > 0) row += "\tstart=" + number(plan.start);
        if (line.uic) row += "\tuic";
        print(row + "\n");
        for (const spice::Loop& loop : plan.loops) print_loop(loop);
    }
}

// `print  tran  v(a)  y=par('v(a)*2')`, and `measure  tran  m1  trig v(a) val=5e-1  targ ...`
void print_outputs(const Circuit& circuit) {
    for (const spice::OutputPlan& plan : circuit.outputs) {
        std::string row = plan.command + "\t" + plan.analysis;
        for (const spice::PlanVariable& v : plan.variables) row += "\t" + v.text();
        print(row + "\n");
    }
    for (const spice::MeasurePlan& plan : circuit.measures) {
        std::string row = "measure\t" + plan.analysis + (plan.is_continuous ? "_cont" : "") +
                          "\t" + std::string(plan.result);
        for (const spice::MeasurePlan::Part& part : plan.parts) {
            row += std::string("\t") + kind_name(part.kind);
            for (const spice::PlanVariable& v : part.variables) row += " " + v.text();
            for (const spice::MeasureNumber& n : part.numbers) {
                row += " " + n.name + "=";
                row += n.expression.empty() ? number(n.value) : "'" + n.expression + "'";
            }
        }
        print(row + "\n");
    }
}

void list_devices(const Circuit& circuit) {
    print("kind\tpath\tnodes\tmodel\tvalues\tm\tparameters\n");
    circuit.for_each_instance([&](const Instance& x) { Lister(circuit, x).print_all(); });
    // The models that the devices name, with the type and the values of the card
    // (type `-`: no card)
    for (std::size_t k = 0; k < circuit.models.size(); ++k) {
        const spice::ModelCard& model = circuit.models[k];
        const string_view type =
            model.card == nullptr ? "-" : model.card->text((*model.card)->type_text);
        print("model\t" + model_name(circuit, static_cast<spice::ModelId>(k)) + "\t" +
              std::string(type) + "\t" + params_text(model.params) + "\n");
    }
    for (const auto& [node, given] : circuit.start_voltages()) {
        print(std::string(given->is_held ? "ic" : "nodeset") + "\t" + circuit.node_name(node) +
              "\t" + number(given->value) + "\n");
    }
    print_temperatures(circuit);
    print_analyses(circuit);
    print_outputs(circuit);
}

void list_nodes(const Circuit& circuit) {
    for (spice::FlatNode k = 0; k < circuit.node_count(); ++k) {
        print(std::to_string(k) + "\t" + circuit.node_name(k) + "\n");
    }
}

// False when no node has the name
bool list_pins(const Circuit& circuit, const std::string& name) {
    const spice::CircuitIndex index(circuit);
    spice::FlatNode node = 0;
    if (!index.find_node(name, node)) return false;
    print(std::to_string(node) + "\t" + circuit.node_name(node) + "\n");
    index.for_each_pin(node, [](const Instance& x, const spice::Device& d, std::size_t pin) {
        print(x.full_name(d.name()) + "\t" + std::to_string(pin + 1) + "\n");
    });
    return true;
}

void list_mosfets(const Circuit& circuit) {
    print("path\tL\tW\tNF\tmodel\n");
    circuit.for_each_instance([&](const Instance& x) {
        for (const spice::MosfetDevice& d : x.cell->mosfets) {
            if (circuit.models[d.model].card == nullptr) continue;
            print(x.full_name(d.name()) + "\t" + number(d.l) + "\t" + number(d.w) + "\t" +
                  spice::plain_text(d.nf) + "\t" + std::string(circuit.models[d.model].name) +
                  "\n");
        }
    });
}

void summary(const Circuit& circuit) {
    using spice::Cell;
    auto count = [](const char* what, spice::Count n) {
        print(std::string(what) + "\t" + std::to_string(n) + "\n");
    };
    count("cells", circuit.cells.size());
    count("instances", circuit.instance_count());
    count("nodes", circuit.node_count());
    count("resistors", circuit.count(&Cell::resistors));
    count("capacitors", circuit.count(&Cell::capacitors));
    count("inductors", circuit.count(&Cell::inductors));
    count("voltage sources", circuit.count(&Cell::voltage_sources));
    count("current sources", circuit.count(&Cell::current_sources));
    count("mosfets", circuit.count(&Cell::mosfets));
    count("bjts", circuit.count(&Cell::bjts));
    count("diodes", circuit.count(&Cell::diodes));
    count("controlled sources", circuit.count(&Cell::controlled_sources));
    count("mutual inductors", circuit.count(&Cell::mutual_inductors));
    count("other devices", circuit.count(&Cell::other_devices));
    count("black boxes", circuit.count(&Cell::black_boxes));
    count("models", circuit.models.size());
    count("analyses", circuit.analyses.size());
    count("outputs", circuit.outputs.size());
    count("measures", circuit.measures.size());
    print_temperatures(circuit);
}

void problems(const Circuit& circuit) {
    for (const spice::ElabProblem& p : circuit.problems) {
        std::string line = p.is_error ? "error: " : "warning: ";
        line += p.file->path + ":" + std::to_string(p.at.line) + ": ";
        if (!p.path.empty()) line += p.path + ": ";
        if (!p.value.empty()) line += p.value + ": ";
        line += p.message;
        if (p.lines > 1) line += " (" + std::to_string(p.lines) + " lines)";
        if (p.count > p.lines) line += " (" + std::to_string(p.count) + " times)";
        print(line + "\n");
    }
    print("errors\t" + std::to_string(circuit.errors) + "\n");
    print("warnings\t" + std::to_string(circuit.warnings) + "\n");
}

// One point of a sweep (`--at 0:2,1`)
struct At {
    spice::Count analysis = 0;
    std::vector<spice::Count> points; // of each loop; kNoPoint: as in the netlist
};
constexpr spice::Count kNoPoint = ~spice::Count{0};

bool read_at(const char* text, At& at) {
    auto read_count = [&](spice::Count& out) {
        char* end = nullptr;
        if (*text < '0' || *text > '9') return false;
        out = std::strtoull(text, &end, 10);
        text = end;
        return true;
    };
    if (!read_count(at.analysis) || *text != ':') return false;
    do {
        ++text;
        spice::Count point = kNoPoint;
        if (*text == '-') {
            ++text;
        } else if (!read_count(point)) {
            return false;
        }
        at.points.push_back(point);
    } while (*text == ',');
    return *text == '\0';
}

// Makes `circuit` that of the point `at`, from the outer loop in. False when it has no such
// point.
bool go_to(const At& at, const spice::Netlist& netlist, spice::ElabOptions& options,
           Circuit& circuit) {
    for (std::size_t k = at.points.size(); k-- > 0;) {
        if (at.points[k] == kNoPoint) continue;
        if (at.analysis >= circuit.analyses.size()) return false;
        const std::vector<spice::Loop>& loops = circuit.analyses[at.analysis].loops;
        if (loops.size() != at.points.size() || at.points[k] >= loops[k].points) return false;
        loops[k].set(at.points[k], options.point);
        spice::elaborate(netlist, options, circuit);
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    enum class Show { Summary, List, Nodes, Node, Mosfets };
    Show show = Show::Summary;
    std::string node;
    std::string subckt;
    spice::ElabOptions options;
    At at;
    std::vector<std::string> files;
    for (int k = 1; k < argc; ++k) {
        std::string arg = argv[k];
        if (arg == "--list") {
            show = Show::List;
        } else if (arg == "--nodes") {
            show = Show::Nodes;
        } else if (arg == "--node") {
            if (++k >= argc) exit_with_usage();
            show = Show::Node;
            node = argv[k];
        } else if (arg == "--mosfets") {
            show = Show::Mosfets;
        } else if (arg == "--no-share") {
            options.share_cells = false;
        } else if (arg == "--subckt") {
            if (++k >= argc) exit_with_usage();
            subckt = argv[k];
        } else if (arg == "--temp") {
            if (++k >= argc) exit_with_usage();
            char* end = nullptr;
            options.point.temperature = std::strtod(argv[k], &end);
            if (end == argv[k] || *end != '\0') exit_with_usage();
        } else if (arg == "--at") {
            if (++k >= argc || !read_at(argv[k], at)) exit_with_usage();
        } else if (argv[k][0] == '-') {
            exit_with_usage();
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

    start = std::chrono::steady_clock::now();
    Circuit circuit;
    if (!spice::elaborate(netlist, options, circuit)) {
        std::fprintf(stderr, "no subckt `%s` at the top level\n", subckt.c_str());
        return 1;
    }
    if (!go_to(at, netlist, options, circuit)) {
        std::fprintf(stderr, "`--at`: the analyses of the deck have no such point\n");
        return 1;
    }
    double elaborated_in = seconds_since(start);

    bool found = true;
    switch (show) {
    case Show::Summary: summary(circuit); break;
    case Show::List: list_devices(circuit); break;
    case Show::Nodes: list_nodes(circuit); break;
    case Show::Node: found = list_pins(circuit, node); break;
    case Show::Mosfets: list_mosfets(circuit); break;
    }
    if (show == Show::Summary || show == Show::List) problems(circuit);
    flush();
    for (const spice::FarRead& far : circuit.far_reads) {
        std::fprintf(stderr, "warning: %s\n", far.message().c_str());
    }
    std::fprintf(stderr, "%s device(s), %s node(s), %s instance(s) of %zu cell(s); "
                         "parsed in %.2f s, elaborated in %.2f s\n",
                 std::to_string(circuit.device_count()).c_str(),
                 std::to_string(circuit.node_count()).c_str(),
                 std::to_string(circuit.instance_count()).c_str(), circuit.cells.size(),
                 parsed_in, elaborated_in);
    if (!found) std::fprintf(stderr, "no node `%s`\n", node.c_str());
    return netlist.has_errors || circuit.errors > 0 || !found ? 1 : 0;
}
