// The answer `summary`.
#include "query/summary.h"

#include <algorithm>
#include <filesystem>
#include <map>
#include <set>
#include <system_error>

#include "hier/roots.h"
#include "netlist/level_walk.h"
#include "query/diagnostics.h"
#include "query/show.h"
#include "query/subckts.h"
#include "query/written.h"
#include "text/command_names.h"

namespace spice::query {

namespace {

namespace fs = std::filesystem;
using std::string;
using std::to_string;

// Different files: a file and its `.lib` sections count once
class FilePaths {
  public:
    void add(const string& path) {
        std::error_code not_found;
        const fs::path real = fs::canonical(path, not_found);
        paths_.insert((not_found ? fs::path(path).lexically_normal() : real).string());
    }
    std::size_t count() const { return paths_.size(); }

  private:
    std::set<string> paths_;
};

std::size_t definitions_in(const Level& level) {
    std::size_t count = 0;
    for_each_level(level, [&](const Level& at) { count += at.subckts.size(); });
    return count;
}

// Why the expanded totals have no number; empty when they have one
string no_totals(const Session& session, const HierFacts& facts) {
    if (session.root_kind() == RootKind::None) return "no top-level instances";
    const string stop = open_end(session);
    if (!stop.empty()) return stop;
    if (facts.instances == kCountOverflow) return "overflow: more than 2^64 instances";
    for (const HierFacts::Devices& devices : facts.devices) {
        if (devices.count == kCountOverflow) return "overflow: more than 2^64 devices";
    }
    return "";
}

// The lines of the circuit that leave something out of the totals, by kind
struct LeftOut {
    std::size_t missing = 0;    // X lines with no definition
    std::size_t other = 0;      // the same, where the name can be no subckt
    std::size_t ports = 0;      // X lines with another number of nodes
    std::size_t conditions = 0; // `.if` lines
};

LeftOut left_out(const Circuit& circuit) {
    LeftOut lines;
    for (const ElabProblem& p : circuit.problems) {
        if (p.count == 0) continue;
        switch (p.kind) {
        case ElabProblem::Kind::MissingSubckt:
            (p.is_error ? lines.missing : lines.other) += p.lines;
            break;
        case ElabProblem::Kind::PortCount: lines.ports += p.lines; break;
        case ElabProblem::Kind::Condition: lines.conditions += p.lines; break;
        default: break;
        }
    }
    return lines;
}

// The caveats on the expanded totals, joined by `; `
string caveats(const Session& session) {
    std::vector<string> notes;
    const LeftOut lines = left_out(session.circuit());
    const auto x_lines = [](std::size_t n) { return counted(n, "`X` line", "`X` lines"); };
    if (const std::size_t n = lines.missing) {
        notes.push_back("lower bound: " + x_lines(n) + " " + plural(n, "calls", "call") +
                        " a subckt with no visible definition, and HSPICE rejects the deck "
                        "(diagnostic `unresolved_subckt`); the instances are not counted");
    }
    if (const std::size_t n = lines.other) {
        notes.push_back("lower bound: " + x_lines(n) + " " + plural(n, "calls", "call") +
                        " a name with no subckt definition, which a Verilog-A module or an "
                        "encrypted block can have (diagnostic `unresolved_subckt`); " +
                        plural(n, "it is", "they are") + " counted neither as instances nor as "
                        "devices");
    }
    if (const std::size_t n = lines.ports) {
        notes.push_back("lower bound: " + x_lines(n) + " " + plural(n, "has", "have") +
                        " a node count that is not the port count of the subckt, and HSPICE "
                        "rejects the deck (diagnostic `port_count_mismatch`); the instances are "
                        "not counted");
    }
    if (const std::size_t n = lines.conditions) {
        notes.push_back("lower bound: " + counted(n, "`.if` condition", "`.if` conditions") +
                        " cannot be computed (diagnostic `if_condition`); " +
                        plural(n, "its block gives", "their blocks give") + " no statements");
    }

    // The errors that no note has yet: those of the load, and the others by code
    std::set<string> of_load = {"file_unreadable"};
    for (const NetlistDiagnostic& nd : session.netlist().diagnostics) {
        of_load.insert(kind_name(nd.diagnostic.kind));
    }
    std::size_t files = 0;
    std::size_t load = 0;
    std::size_t encrypted = 0;
    std::map<string, std::size_t> errors;
    for (const Diag& d : session.diagnostics()) {
        if (d.code == "encrypted_block") ++encrypted;
        if (d.level != DiagLevel::Error) continue;
        ++(d.code == "file_unreadable" ? files : of_load.count(d.code) ? load : errors[d.code]);
    }
    for (const char* code : {"unresolved_subckt", "port_count_mismatch", "if_condition"}) {
        errors.erase(code);
    }
    if (const std::size_t n = files) {
        notes.push_back("lower bound: " + counted(n, "line names", "lines name") +
                        " a file that cannot be read (diagnostic `file_unreadable`); the elements "
                        "and instances of the file are not counted");
    }
    if (const std::size_t n = encrypted) {
        notes.push_back("lower bound: " + counted(n, "encrypted block", "encrypted blocks") +
                        " (`.prot freelib`, diagnostic `encrypted_block`) not read; the elements "
                        "and instances inside are not counted");
    }
    if (const std::size_t n = load) {
        notes.push_back("caveat: the load gave " +
                        counted(n, "error diagnostic", "error diagnostics") +
                        "; an element line whose nodes an error hides is not counted");
    }
    if (!errors.empty()) {
        string codes;
        for (const auto& [code, count] : errors) {
            codes += (codes.empty() ? "" : ", ") + ticked(code) + " " + to_string(count);
        }
        notes.push_back("caveat: HSPICE rejects the deck for other errors, which do not change "
                        "the counts (diagnostics " + codes + ")");
    }
    string joined;
    for (const string& note : notes) joined += (joined.empty() ? "" : "; ") + note;
    return joined;
}

} // namespace

Summary summary(const Session& session) {
    const Netlist& netlist = session.netlist();
    Summary answer;
    FilePaths files;
    FilePaths missing_files;
    for (const auto& file : session.deck().files) files.add(file->path);
    for (const IncludeResult& include : session.deck().includes) {
        if (include.ok()) continue;
        files.add(include.path);
        if (include.error.kind == DiagnosticKind::Io) missing_files.add(include.path);
    }
    answer.files = files.count();
    answer.missing_files = missing_files.count();
    answer.definitions = all_definitions(netlist).size();
    for (const Level& run : netlist.alters) answer.alter_definitions += definitions_in(run);
    switch (session.root_kind()) {
    case RootKind::TopLevel: answer.root = "top-level"; break;
    case RootKind::Subckt: answer.root = "subckt:" + qualified_name(*session.root()); break;
    case RootKind::None: answer.root = "none"; break;
    }
    for (const ElementLine* line : written_elements(netlist.top)) {
        if (line->kind() == RecordKind::SubcktCall) ++answer.top_level_instances;
    }

    const HierFacts& facts = session.facts();
    answer.expanded_note = no_totals(session, facts);
    answer.has_expanded = answer.expanded_note.empty();
    if (answer.has_expanded) {
        for (const HierFacts::Devices& devices : facts.devices) {
            if (devices.count == 0) continue;
            std::uint64_t& total = answer.expanded_devices[kind_name(devices.kind, devices.letter)];
            total = add_counts(total, devices.count);
        }
        answer.expanded_instances = facts.instances - (session.root() != nullptr ? 1 : 0);
        answer.expanded_note = caveats(session);
    }
    for (const AnalysisPlan& plan : session.analyses().plans) {
        ++answer.analyses[command_of(plan.line->text((*plan.line)->name))];
    }
    answer.parhier = session.top().scope.parhier() == ParHier::Global ? "global" : "local";

    const std::vector<Diag>& diags = session.diagnostics();
    answer.diagnostics_count = diags.size();
    auto rows = [&](const char* code) {
        return static_cast<std::size_t>(std::count_if(
            diags.begin(), diags.end(), [&](const Diag& d) { return d.code == string(code); }));
    };
    answer.missing_subckts = rows("unresolved_subckt");
    answer.missing_models = rows("unresolved_model");
    answer.errors = static_cast<std::size_t>(std::count_if(
        diags.begin(), diags.end(), [](const Diag& d) { return d.level == DiagLevel::Error; }));
    answer.alter_runs = netlist.alters.size();

    auto add = [&](const char* type, std::uint64_t count) {
        if (count == 0) return;
        std::uint64_t& total = answer.expanded_parasitics[type];
        total = add_counts(total, count);
    };
    session.with_dspf([&](dspf::DspfFiles& files) {
        for (const dspf::IncludedDspf& dspf : files.included()) {
            DspfFile row;
            row.file = dspf.file().file->path;
            row.mode = "included";
            if (dspf.def() != nullptr) row.subckt = qualified_name(*dspf.def());
            row.nets = dspf.blocks();
            row.resistors = dspf.resistors();
            row.capacitors = dspf.capacitors();
            answer.dspf.push_back(std::move(row));
            if (!answer.has_expanded) continue;
            std::uint64_t copies = 0;
            if (dspf.def() == nullptr) {
                copies = session.root() == nullptr ? 1 : 0;
            } else if (const HierFacts::Definition* def = facts.definition(dspf.def())) {
                copies = def->copies;
            }
            add("capacitor", multiply_counts(copies, dspf.capacitors()));
            add("resistor", multiply_counts(copies, dspf.resistors()));
        }
        for (const dspf::BackAnnotated& ba : files.back_annotated()) {
            if (ba.status != dspf::BackAnnotated::Status::Read) continue;
            DspfFile row;
            row.file = ba.option.file;
            row.mode = "sim_dspf";
            row.scope = ba.option.scope;
            if (ba.target.def != nullptr) row.subckt = qualified_name(*ba.target.def);
            row.nets = ba.blocks.size();
            for (const dspf::DspfNet& net : ba.blocks) {
                row.resistors += net.r.count;
                row.capacitors += net.c.count;
            }
            for (const dspf::BlockFit& fit : ba.fits) {
                switch (fit.kind) {
                case dspf::BlockFit::Kind::Unmatched:
                case dspf::BlockFit::Kind::InstanceMissing:
                case dspf::BlockFit::Kind::NetMissing: ++row.unmatched_nets; break;
                case dspf::BlockFit::Kind::Below: ++row.nets_below; break;
                case dspf::BlockFit::Kind::Net: break;
                }
            }
            row.nets_not_expanded = ba.not_expanded.size();
            row.instance_pins = DspfPins{ba.records, ba.resolved};
            // a flat file that fits says nothing of its pins
            row.has_instance_pins = ba.hierarchical || ba.resolved < ba.records;
            answer.dspf.push_back(std::move(row));
        }
    });
    answer.top_level_connects = connect_statements(session, nullptr);
    return answer;
}

} // namespace spice::query
