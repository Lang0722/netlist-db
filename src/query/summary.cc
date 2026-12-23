// The answer `summary`.
#include "query/summary.h"

#include <algorithm>
#include <filesystem>
#include <initializer_list>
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
    for (const HierFacts::Problem& p : facts.problems) {
        if (p.count == 0) continue;
        if (p.error.kind == SelectError::Kind::Recursive) {
            return "a call cycle: a definition is instantiated inside an instance of itself, and "
                   "HSPICE rejects the deck (diagnostic `subckt_cycle`)";
        }
        if (p.error.kind == SelectError::Kind::TooDeep) {
            return "the instance paths are deeper than " + to_string(kMaxHierarchyDepth) +
                   " levels (diagnostic `hierarchy_too_deep`)";
        }
    }
    if (facts.instances == kCountOverflow) return "overflow: more than 2^64 instances";
    for (const HierFacts::Devices& devices : facts.devices) {
        if (devices.count == kCountOverflow) return "overflow: more than 2^64 devices";
    }
    return "";
}

// The caveats on the expanded totals, joined by `; `
string caveats(const Session& session, const HierFacts& facts) {
    std::vector<string> notes;
    // The X lines on instance paths with no visible definition, by why they
    // can still run
    std::size_t unresolved = 0;
    std::size_t unresolved_protected = 0;
    std::size_t unresolved_verilog_a = 0;
    CardFinder cards;
    for (const HierFacts::XLine& x : facts.x_lines) {
        for (const HierFacts::Binding& binding : x.bindings) {
            if (binding.def != nullptr || binding.count == 0) continue;
            switch (callee_of(session, cards, x).kind) {
            case Callee::Kind::None: ++unresolved; break;
            case Callee::Kind::Protected: ++unresolved_protected; break;
            case Callee::Kind::ModelType:
            case Callee::Kind::Hdl: ++unresolved_verilog_a; break;
            }
            break;
        }
    }
    std::size_t ports = 0;
    std::size_t conditions = 0;
    for (const HierFacts::Problem& p : facts.problems) {
        if (p.count == 0) continue;
        if (p.error.kind == SelectError::Kind::NodeCount) ++ports;
        if (p.error.kind == SelectError::Kind::Condition) ++conditions;
    }
    if (std::size_t n = unresolved) {
        notes.push_back("lower bound: " + counted(n, "`X` line", "`X` lines") + " " +
                        plural(n, "calls", "call") +
                        " a subckt with no visible definition on some instance paths, and "
                        "HSPICE rejects the deck (diagnostic `unresolved_subckt`); the instances "
                        "they would make are not counted");
    }
    if (std::size_t n = unresolved_protected) {
        notes.push_back("lower bound: " + counted(n, "`X` line", "`X` lines") +
                        " on instance paths " + plural(n, "calls", "call") +
                        " a subckt with no visible definition, which a `.prot` region (not "
                        "parsed) can define (golden `prot_subckt`: HSPICE runs the deck); the "
                        "instances they make are not counted");
    }
    if (std::size_t n = unresolved_verilog_a) {
        notes.push_back(counted(n, "`X` line", "`X` lines") + " on instance paths " +
                        plural(n, "calls", "call") +
                        " a name with no subckt definition, which can be a Verilog-A module "
                        "(`.hdl`) or a model of one (diagnostic `unresolved_subckt`); " +
                        plural(n, "it is", "they are") +
                        " counted neither as subckt instances nor as devices");
    }
    if (std::size_t n = ports) {
        notes.push_back("lower bound: " + counted(n, "`X` line", "`X` lines") +
                        " on instance paths " + plural(n, "has", "have") +
                        " a node count that is not the port count of the subckt " +
                        plural(n, "it calls", "they call") +
                        ", and HSPICE rejects the deck (diagnostic `port_count_mismatch`); " +
                        plural(n, "its", "their") + " instances are not counted");
    }
    if (std::size_t n = conditions) {
        notes.push_back("lower bound: " + counted(n, "`.if` condition", "`.if` conditions") +
                        " on instance paths cannot be computed (diagnostic `if_condition`); " +
                        plural(n, "its block gives", "their blocks give") + " no statements");
    }
    std::map<string, std::size_t> errors; // by code, those that no note has yet
    std::size_t regions = 0;
    for (const Diag& d : session.diagnostics()) {
        if (d.level == DiagLevel::Error) ++errors[d.code];
        if (d.code == "protected_region") ++regions;
    }
    auto take = [&](std::initializer_list<const char*> codes) {
        std::size_t n = 0;
        for (const char* code : codes) {
            n += errors[code];
            errors.erase(code);
        }
        return n;
    };
    // The notes above, and those of `no_totals`, count these in the facts
    take({"subckt_cycle", "hierarchy_too_deep", "port_count_mismatch", "if_condition",
          "unresolved_subckt", "hierarchy_problem"});
    if (std::size_t n = take({"file_unreadable"})) {
        notes.push_back("lower bound: " + counted(n, "line names", "lines name") +
                        " a file that cannot be read (diagnostic `file_unreadable`); the elements "
                        "and instances of the file are not counted");
    }
    if (std::size_t n = take({"unresolved_model"})) {
        notes.push_back("caveat: " + counted(n, "model", "models") + " of elements on instance "
                        "paths " + plural(n, "has", "have") +
                        " no card (diagnostic `unresolved_model`); the elements are counted");
    }
    if (std::size_t n = take({"m_not_positive"})) {
        notes.push_back("caveat: " + counted(n, "element or `X` line", "element or `X` lines") +
                        " on instance paths " + plural(n, "has", "have") +
                        " `m` <= 0, and HSPICE rejects the deck (diagnostic `m_not_positive`); "
                        "they are counted");
    }
    if (std::size_t n = take({"duplicate_element"})) {
        notes.push_back("caveat: " + counted(n, "element or `X` line", "element or `X` lines") +
                        " on instance paths " + plural(n, "has", "have") +
                        " the name of an earlier line of " + plural(n, "its", "their") +
                        " definition, and HSPICE rejects the deck (diagnostic "
                        "`duplicate_element`); " +
                        plural(n, "it is", "they are") + " counted");
    }
    if (std::size_t n = take({"connect_ports"})) {
        notes.push_back("caveat: " + counted(n, "`.connect` statement", "`.connect` statements") +
                        " on instance paths " + plural(n, "joins", "join") + " two ports of " +
                        plural(n, "its", "their") +
                        " subckt, and HSPICE rejects the deck (diagnostic `connect_ports`); the "
                        "counts do not change");
    }
    if (std::size_t n = take({"connect_ground"})) {
        notes.push_back("caveat: " + counted(n, "`.connect` statement", "`.connect` statements") +
                        " on instance paths " + plural(n, "replaces", "replace") +
                        " ground by another node, and HSPICE rejects the deck (diagnostic "
                        "`connect_ground`); the counts do not change");
    }
    if (std::size_t n =
            take({"undefined_param", "override_self", "statistical_in_element",
                  "statistical_in_param", "name_then_model", "inductor_model_level"})) {
        notes.push_back("caveat: " + counted(n, "line", "lines") + " " + plural(n, "has", "have") +
                        " a form that HSPICE rejects (diagnostics `undefined_param`, "
                        "`override_self`, `statistical_in_element`, `statistical_in_param`, "
                        "`name_then_model`, `inductor_model_level`); the counts do not change");
    }
    std::size_t others = 0; // the errors of the load
    for (const auto& [code, count] : errors) others += count;
    if (std::size_t n = others) {
        notes.push_back("caveat: the load gave " +
                        counted(n, "error diagnostic", "error diagnostics") +
                        "; an element line whose nodes an error hides is not counted");
    }
    if (std::size_t n = regions) {
        notes.push_back("caveat: " + counted(n, "protected region", "protected regions") +
                        " (`.prot`, diagnostic `protected_region`) not parsed; the elements and "
                        "instances inside are not counted");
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
        answer.expanded_note = caveats(session, facts);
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
