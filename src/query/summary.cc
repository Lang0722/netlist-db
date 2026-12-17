// The answer `summary`.
#include "query/summary.h"

#include <algorithm>
#include <filesystem>
#include <iterator>
#include <system_error>

#include "hier/roots.h"
#include "query/diagnostics.h"
#include "query/show.h"
#include "query/subckts.h"
#include "query/written.h"

namespace spice::query {

namespace {

namespace fs = std::filesystem;
using std::string;
using std::to_string;

// The files read (a file and its `.lib` sections count once), and the
// includes that could not be read, as the line names them
std::size_t distinct_files(const Deck& deck) {
    std::vector<string> paths;
    auto add = [&](const string& path) {
        std::error_code not_found;
        fs::path real = fs::canonical(path, not_found);
        paths.push_back(not_found ? path : real.string());
    };
    for (const auto& file : deck.files) add(file->path);
    for (const IncludeResult& include : deck.includes) {
        if (!include.ok()) add(include.path);
    }
    std::sort(paths.begin(), paths.end());
    return static_cast<std::size_t>(std::unique(paths.begin(), paths.end()) - paths.begin());
}

std::size_t definitions_in(const Level& level) {
    std::size_t count = level.subckts.size();
    for (const SubcktDef& def : level.subckts) count += definitions_in(def.body);
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) count += definitions_in(branch.level);
    }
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
    const UnresolvedEscape escapes(session);
    for (const HierFacts::XLine& x : facts.x_lines) {
        for (const HierFacts::Binding& binding : x.bindings) {
            if (binding.def != nullptr || binding.count == 0) continue;
            string type;
            switch (escapes.of(x, type)) {
            case UnresolvedEscape::Kind::None: ++unresolved; break;
            case UnresolvedEscape::Kind::Protected: ++unresolved_protected; break;
            case UnresolvedEscape::Kind::ModelType:
            case UnresolvedEscape::Kind::Hdl: ++unresolved_verilog_a; break;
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
    const std::vector<Diag>& diags = session.diagnostics();
    // The errors of the diagnostic `code`
    auto errors_of = [&](const char* code) {
        return static_cast<std::size_t>(
            std::count_if(diags.begin(), diags.end(), [&](const Diag& d) {
                return d.level == DiagLevel::Error && d.code == code;
            }));
    };
    if (std::size_t n = errors_of("m_not_positive")) {
        notes.push_back("caveat: " + counted(n, "element or `X` line", "element or `X` lines") +
                        " on instance paths " + plural(n, "has", "have") +
                        " `m` <= 0, and HSPICE rejects the deck (diagnostic `m_not_positive`); "
                        "they are counted");
    }
    if (std::size_t n = errors_of("duplicate_element")) {
        notes.push_back("caveat: " + counted(n, "element or `X` line", "element or `X` lines") +
                        " on instance paths " + plural(n, "has", "have") +
                        " the name of an earlier line of " + plural(n, "its", "their") +
                        " definition, and HSPICE rejects the deck (diagnostic "
                        "`duplicate_element`); " +
                        plural(n, "it is", "they are") + " counted");
    }
    if (std::size_t n = errors_of("connect_ports")) {
        notes.push_back("caveat: " + counted(n, "`.connect` statement", "`.connect` statements") +
                        " on instance paths " + plural(n, "joins", "join") + " two ports of " +
                        plural(n, "its", "their") +
                        " subckt, and HSPICE rejects the deck (diagnostic `connect_ports`); the "
                        "counts do not change");
    }
    if (std::size_t n = errors_of("connect_ground")) {
        notes.push_back("caveat: " + counted(n, "`.connect` statement", "`.connect` statements") +
                        " on instance paths " + plural(n, "replaces", "replace") +
                        " ground by another node, and HSPICE rejects the deck (diagnostic "
                        "`connect_ground`); the counts do not change");
    }
    constexpr const char* kRejectedForms[] = {"undefined_param", "override_self",
                                              "statistical_in_element", "name_then_model",
                                              "inductor_model_level"};
    std::size_t forms = 0;
    for (const char* code : kRejectedForms) forms += errors_of(code);
    if (std::size_t n = forms) {
        notes.push_back("caveat: " + counted(n, "line", "lines") + " " + plural(n, "has", "have") +
                        " a form that HSPICE rejects (diagnostics `undefined_param`, "
                        "`override_self`, `statistical_in_element`, `name_then_model`, "
                        "`inductor_model_level`); the counts do not change");
    }
    // The errors of the load: those of no note above
    constexpr const char* kNoted[] = {"m_not_positive",     "duplicate_element",   "subckt_cycle",
                                      "hierarchy_too_deep", "port_count_mismatch", "if_condition",
                                      "unresolved_subckt",  "hierarchy_problem",   "connect_ports",
                                      "connect_ground"};
    const auto errors =
        static_cast<std::size_t>(std::count_if(diags.begin(), diags.end(), [&](const Diag& d) {
            auto is = [&](const char* code) { return d.code == code; };
            return d.level == DiagLevel::Error &&
                   std::none_of(std::begin(kNoted), std::end(kNoted), is) &&
                   std::none_of(std::begin(kRejectedForms), std::end(kRejectedForms), is);
        }));
    if (std::size_t n = errors) {
        notes.push_back("caveat: the load gave " +
                        counted(n, "error diagnostic", "error diagnostics") +
                        "; a statement that an error skipped is not counted");
    }
    const auto regions = static_cast<std::size_t>(std::count_if(
        diags.begin(), diags.end(), [](const Diag& d) { return d.code == "protected_region"; }));
    if (std::size_t n = regions) {
        notes.push_back("caveat: " + counted(n, "protected region", "protected regions") +
                        " (`.prot`, diagnostic `protected_region`) not parsed; the elements and "
                        "instances inside are not counted");
    }
    string joined;
    for (const string& note : notes) joined += (joined.empty() ? "" : "; ") + note;
    return joined;
}

void add_total(std::vector<TypeTotal>& totals, const string& type, std::uint64_t count) {
    if (count == 0) return;
    for (TypeTotal& total : totals) {
        if (total.type == type) {
            total.count = add_counts(total.count, count);
            return;
        }
    }
    totals.push_back({type, count});
}

void sort_totals(std::vector<TypeTotal>& totals) {
    std::sort(totals.begin(), totals.end(),
              [](const TypeTotal& a, const TypeTotal& b) { return a.type < b.type; });
}

} // namespace

Summary summary(const Session& session) {
    const Netlist& netlist = session.netlist();
    Summary answer;
    answer.files = distinct_files(session.deck());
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
            add_total(answer.expanded_devices, kind_name(devices.kind, devices.letter),
                      devices.count);
        }
        sort_totals(answer.expanded_devices);
        answer.expanded_instances = facts.instances - (session.root() != nullptr ? 1 : 0);
        answer.expanded_note = caveats(session, facts);
    }
    answer.parhier = session.top().scope.parhier() == ParHier::Global ? "global" : "local";

    const std::vector<Diag>& diags = session.diagnostics();
    answer.diagnostics_count = diags.size();
    answer.errors = static_cast<std::size_t>(std::count_if(
        diags.begin(), diags.end(), [](const Diag& d) { return d.level == DiagLevel::Error; }));
    answer.alter_runs = netlist.alters.size();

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
            add_total(answer.expanded_parasitics, "capacitor",
                      multiply_counts(copies, dspf.capacitors()));
            add_total(answer.expanded_parasitics, "resistor",
                      multiply_counts(copies, dspf.resistors()));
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
        return 0;
    });
    sort_totals(answer.expanded_parasitics);
    answer.top_level_connects = connect_statements(session, nullptr);
    return answer;
}

} // namespace spice::query
