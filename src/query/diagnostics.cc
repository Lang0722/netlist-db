// The diagnostics of a load, gathered from the parse, the netlist build, the
// circuit and the DSPF files.
#include "query/diagnostics.h"

#include <algorithm>
#include <set>
#include <utility>

#include "dspf/format/scanner.h"
#include "dspf/terminal.h"
#include "hier/path.h"
#include "hier/roots.h"
#include "netlist/level_nets.h"
#include "netlist/level_walk.h"
#include "query/doc_order.h"
#include "query/nets.h"
#include "query/show.h"
#include "query/written.h"
#include "text/chars.h"
#include "text/command_names.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;
using std::to_string;

// The most names a diagnostic shows of a list
constexpr std::size_t kShown = 5;

// Calls `f` with each scope of a parsed file: its own, and the bodies of the
// `.subckt` lines in it
template <class F>
void for_each_scope(const Scope& scope, F& f) {
    f(scope);
    for (const Subckt& def : scope.subckts) for_each_scope(def.body, f);
}

class Gather {
  public:
    explicit Gather(const Session& session)
        : session_(session), order_(session.deck()), top_(top_level(session.netlist())),
          paths_(session.netlist(), top_) {}

    void title_line();
    void netlist();
    void file_notes();
    void lib_overrides();
    void commands();
    void analyses();
    void outputs();
    void parhier_values();
    void alter_blocks();
    // Sorts what was gathered in reading order, and drops repeats (a file
    // read twice)
    void sort_read();
    void connects();
    void circuit();
    void included_dspf();
    void sim_dspf();

    std::vector<Diag> take() { return std::move(diags_); }

  private:
    void add(DiagLevel level, const char* code, string message, const SourceFile* file = nullptr,
             std::uint32_t line = 0);
    void add_at(DiagLevel level, const char* code, string message, Loc loc);
    // `message` and the line of the statement at `pos` of `file`
    void add_statement(DiagLevel level, const char* code, string message, const SourceFile* file,
                       Pos pos);
    // For a record path that names no instance with its first name: what it
    // would name without its first letter (`MXB0/XI0/MN1`), or empty
    string letter_hint(const dspf::BackAnnotated& ba, const dspf::RecordMiss& r);
    // Whether an instance path reaches `def` (null: the top level)
    bool is_reached(const SubcktDef* def) const;
    // Calls `f(def, level)` with the top level (`def` null) and with each definition
    template <class F>
    void for_each_cell(F& f) const {
        f(nullptr, session_.netlist().top);
        for (const SubcktDef* def : all_definitions(session_.netlist())) f(def, def->body);
    }

    const Session& session_;
    const DocOrder order_;
    // Not that of the session: a level keeps the values that it computes, and another thread
    // can ask for one at this time
    const TopLevel top_;
    PathFinder paths_; // for `letter_hint`
    std::vector<Diag> diags_;
    std::vector<DocOrder::Key> keys_; // by diagnostic
};

void Gather::add(DiagLevel level, const char* code, string message, const SourceFile* file,
                 std::uint32_t line) {
    Diag d;
    d.level = level;
    d.code = code;
    d.message = std::move(message);
    d.has_loc = file != nullptr;
    if (d.has_loc) d.loc = session_.loc(file, line);
    diags_.push_back(std::move(d));
    keys_.push_back(order_.key(file, line));
}

void Gather::add_at(DiagLevel level, const char* code, string message, Loc loc) {
    Diag d;
    d.level = level;
    d.code = code;
    d.message = std::move(message);
    d.has_loc = true;
    d.loc = std::move(loc);
    diags_.push_back(std::move(d));
    keys_.push_back(order_.key(nullptr, 0));
}

void Gather::add_statement(DiagLevel level, const char* code, string message,
                           const SourceFile* file, Pos pos) {
    if (file == nullptr || !pos.is_set()) return add(level, code, std::move(message));
    message += ". Line: `" + line_at(file->text, pos.start) + "`";
    add(level, code, std::move(message), file, pos.line);
}

void Gather::title_line() {
    const Deck& deck = session_.deck();
    const SourceFile& top = *deck.files[deck.top_files[0]];
    if (!top.has_title_info) return;
    const string_view line = text_of(top.text, top.title_info.line);
    add(DiagLevel::Info, "title_line",
        top.title_info.message + ". Line: `" + line_at(line, 0) + "`", &top, 1);
}

// What the parser did with the statement of a diagnostic, or null
const char* skipped_text(const NetlistDiagnostic& nd) {
    const Diagnostic& d = nd.diagnostic;
    switch (d.kind) {
    case DiagnosticKind::Io: return "Its statements are missing";
    case DiagnosticKind::NoLibSection: return "This `.lib` call loads nothing";
    case DiagnosticKind::StrayEnds:
    case DiagnosticKind::AnalysisInSubckt:
    case DiagnosticKind::StrayCond:
    case DiagnosticKind::AfterElse: return "It was ignored";
    case DiagnosticKind::MissingEnds: return "The definition takes the rest of the file";
    case DiagnosticKind::MissingUnprot:
        return "The rest of the file is encrypted text, and was not read";
    case DiagnosticKind::PlusAfterTitle: return "Its lines were skipped";
    case DiagnosticKind::TrailingText: {
        const string text = line_at(nd.file->text, d.pos.start);
        const string_view line = trim_start(text);
        if (starts_with_ignore_case(line, ".ends") || starts_with_ignore_case(line, ".eom")) {
            return "The text was ignored, and the line still ends its definition";
        }
        break;
    }
    default: break;
    }
    switch (d.kept) {
    case Diagnostic::Kept::Statement: return nullptr;
    case Diagnostic::Kept::Nodes:
        return "Its nodes are read, and a value after the error can be missing";
    case Diagnostic::Kept::Nothing: return "The statement was skipped";
    }
    return nullptr;
}

void Gather::netlist() {
    for (const NetlistDiagnostic& nd : session_.netlist().diagnostics) {
        const Diagnostic& d = nd.diagnostic;
        const DiagLevel level = d.is_warning() ? DiagLevel::Warning : DiagLevel::Error;
        if (d.kind == DiagnosticKind::LoneCr || d.kind == DiagnosticKind::Encoding ||
            d.kind == DiagnosticKind::Semicolon) {
            // About the text of a whole file
            add(level, kind_name(d.kind), "\"" + nd.file->path + "\": " + d.message, nd.file,
                d.pos.line);
            continue;
        }
        string message = d.message;
        const char* then = skipped_text(nd);
        if (then != nullptr) message += string(". ") + then;
        if (d.kind == DiagnosticKind::DuplicateSubckt || d.kind == DiagnosticKind::DuplicateModel) {
            message += ". HSPICE rejects this deck (golden ";
            message += d.kind == DiagnosticKind::DuplicateModel ? "`inc_twice_params`"
                                                                : "`dup_subckt`, `hier_dup_nested`";
            message += "). Queries use the last definition";
        }
        if (d.kind == DiagnosticKind::ParamNoValue) message += ". Only this item was skipped";
        if (d.kind == DiagnosticKind::Unknown) {
            // HSPICE P-2019.06: `unknown command ".step" is ignored` (golden `step_param`)
            const string_view name = text_of(nd.file->text, d.at);
            if (equals_ignore_case(name, "endl")) {
                message = "`.endl` with no `.lib` section open: HSPICE P-2019.06 ignores it "
                          "and says nothing (probe `ol_endl_alone`). It was ignored";
            } else {
                message = "unknown command `." + string(name) +
                          "`: HSPICE P-2019.06 ignores it with a warning (golden `step_param`)" +
                          (equals_ignore_case(name, "step") ? " and sweeps nothing" : "") +
                          ". It was ignored";
            }
        }
        // At the line of the word it is about, which can be a `+` line
        const Pos pos = d.at.len > 0 ? Pos{d.at.start, d.at.line} : d.pos;
        add_statement(level, kind_name(d.kind), std::move(message), nd.file, pos);
    }
}

void Gather::file_notes() {
    for (const auto& file : session_.deck().files) {
        const SourceFile& f = *file;
        auto notes = [&](const Scope& scope) {
            for (std::uint32_t line : scope.ignored_ends) {
                add(DiagLevel::Warning, "end_in_include",
                    "`.end` in \"" + f.path +
                        "\", which is an included file (or a `.lib` section): HSPICE ignores "
                        "it, with a warning, and reads the lines after it. So does the loader",
                    &f, line);
            }
        };
        for_each_scope(f.root, notes);
        if (f.has_after_end && f.after_end.lines > 0) {
            const std::uint32_t n = f.after_end.lines;
            add(DiagLevel::Info, "after_end",
                to_string(n) +
                    (n == 1 ? " line after `.end` was not read: it does"
                            : " lines after `.end` were not read: they do") +
                    " not join this deck, as in HSPICE. A second deck after `.end` (HSPICE runs "
                    "it as a second job) is not loaded",
                &f, f.after_end.line);
        }
    }
}

void Gather::lib_overrides() {
    const std::vector<LibOverride>& asked = session_.options().lib_overrides;
    const std::vector<bool>& matched = session_.deck().lib_override_matched;
    for (std::size_t k = 0; k < asked.size(); ++k) {
        if (k < matched.size() && matched[k]) continue;
        add(DiagLevel::Warning, "lib_override_unused",
            "the override of section `" + asked[k].from + "` of \"" + asked[k].file + "\" (to `" +
                asked[k].to + "`) matched no `.lib` call: it changed nothing");
    }
}

// The commands of every level and run as written that no query reads, one
// note for each command at its first line
void Gather::commands() {
    static constexpr string_view kNotRead[] = {"hdl", "save", "tf", "noise", "sens", "four"};
    struct Count {
        string name;
        std::size_t count = 0;
        const SourceFile* file = nullptr;
        std::uint32_t line = 0;
        DocOrder::Key key;
    };
    std::vector<Count> counts;
    std::set<std::pair<const SourceFile*, std::uint32_t>> read; // a file read twice counts once
    auto add_line = [&](const SourceFile* file, Span written) {
        const string name = command_of(text_of(file->text, written));
        if (std::find(std::begin(kNotRead), std::end(kNotRead), name) == std::end(kNotRead)) {
            return;
        }
        if (!read.insert({file, written.line}).second) return;
        const DocOrder::Key key = order_.key(file, written.line);
        auto it = std::find_if(counts.begin(), counts.end(),
                               [&](const Count& c) { return c.name == name; });
        if (it == counts.end()) {
            counts.push_back(Count{name, 1, file, written.line, key});
        } else {
            ++it->count;
            if (key < it->key) {
                it->file = file;
                it->line = written.line;
                it->key = key;
            }
        }
    };
    auto count = [&](const Level& level) {
        for (const Item<Command>& command : level.commands) add_line(command.file, command->name);
    };
    for_each_level(session_.netlist().top, count);
    for (const Level& run : session_.netlist().alters) for_each_level(run, count);
    for (const Count& c : counts) {
        string message = to_string(c.count) + " `." + c.name + "` " +
                         plural(c.count, "line", "lines") +
                         ": analysis and output commands are not simulated by the queries";
        add(DiagLevel::Info, "analysis_commands", std::move(message), c.file, c.line);
    }
}

// `.option parhier` with a value that is neither `local` nor `global`: the
// engine reads it as `global` (src/netlist/levels.cc)
void Gather::parhier_values() {
    auto check = [&](const Item<Option>& option, bool) {
        if (!equals_ignore_case(option.text(option->name), "parhier")) return;
        const Value& value = option->value;
        if (!value.is_set()) return;
        const string_view text = trim(option.text(value.text()));
        if (equals_ignore_case(text, "local") || equals_ignore_case(text, "global")) return;
        add(DiagLevel::Warning, "bad_option_value",
            "`.option parhier=" + string(text) +
                "`: the value is not `local` or `global`, so it is read as `global`",
            option.file, option->name.line);
    };
    for_each_written(session_.netlist().top, &Level::options, &BlockPlace::options, check);
}

// Each `.alter` line that starts a run, numbered in reading order
void Gather::alter_blocks() {
    std::set<std::pair<const SourceFile*, std::uint32_t>> in_subckt;
    for (const NetlistDiagnostic& nd : session_.netlist().diagnostics) {
        if (nd.diagnostic.kind == DiagnosticKind::AlterInSubckt) {
            in_subckt.insert({nd.file, nd.diagnostic.pos.line});
        }
    }
    std::vector<std::pair<DocOrder::Key, const SourceFile*>> lines;
    for (const auto& file : session_.deck().files) {
        for (const Alter& alter : file->root.alters) {
            if (in_subckt.count({file.get(), alter.pos.line}) != 0) continue;
            lines.push_back({order_.key(file.get(), alter.pos.line), file.get()});
        }
    }
    std::sort(lines.begin(), lines.end());
    for (std::size_t k = 0; k < lines.size(); ++k) {
        add(DiagLevel::Info, "alter_block",
            ".alter #" + to_string(k + 1) +
                ": answers describe the first run only; the statements of this block (up to the "
                "next `.alter`) are not applied",
            lines[k].second, lines[k].first.second);
    }
}

void Gather::sort_read() {
    std::vector<std::size_t> by(diags_.size());
    for (std::size_t k = 0; k < by.size(); ++k) by[k] = k;
    std::stable_sort(by.begin(), by.end(),
                     [&](std::size_t a, std::size_t b) { return keys_[a] < keys_[b]; });
    std::vector<Diag> sorted;
    std::vector<DocOrder::Key> keys;
    std::size_t line_from = 0; // the first of `sorted` with the key of the last
    for (std::size_t k : by) {
        const Diag& d = diags_[k];
        if (keys.empty() || keys.back() != keys_[k]) line_from = sorted.size();
        auto same = [&](const Diag& e) {
            return e.code == d.code && e.message == d.message && e.loc.file == d.loc.file;
        };
        if (std::any_of(sorted.begin() + static_cast<std::ptrdiff_t>(line_from), sorted.end(),
                        same)) {
            continue;
        }
        sorted.push_back(std::move(diags_[k]));
        keys.push_back(keys_[k]);
    }
    diags_ = std::move(sorted);
    keys_ = std::move(keys);
}

// The problems of the `.connect` statements of each level, with all the
// branches of its `.if` blocks as written (decks of scripts/hspice_kit/connect)
void Gather::connects() {
    auto check = [&](const SubcktDef* def, const Level& level) {
        std::vector<const Item<Connect>*> statements;
        auto add_statement = [&](const Item<Connect>& item, bool) { statements.push_back(&item); };
        for_each_written(level, &Level::connects, &BlockPlace::connects, add_statement);
        if (statements.empty()) return;
        std::vector<string_view> used;
        for (const ElementLine* line : written_elements(level)) line_nodes(*line, used);
        const std::vector<string_view> in_dspf = session_.with_dspf(
            [&](dspf::DspfFiles& files) { return dspf_nodes(files.included_in(def)); });
        used.insert(used.end(), in_dspf.begin(), in_dspf.end());
        const ConnectJoins joins = join_nodes(statements, port_names(def), used);
        const string place = def_place(def);
        const bool reached = is_reached(def);
        for (const ConnectProblem& p : joins.problems) {
            // HSPICE rejects a deck only for a definition that an instance
            // path reaches (golden/NOTES.md)
            const bool rejected = p.kind == ConnectProblem::Kind::TwoPorts ||
                                  p.kind == ConnectProblem::Kind::GroundReplaced;
            if (rejected && !reached) continue;
            const Item<Connect>& item = *statements[p.statement];
            const string written =
                ".connect " + string(item.text(item->node1)) + " " + string(item.text(item->node2));
            DiagLevel level = DiagLevel::Warning;
            const char* code = "";
            string message;
            const string kit = " of `scripts/hspice_kit/connect`";
            const string line = ". Line: `" + line_at(item.file->text, item->node1.start) + "`";
            switch (p.kind) {
            case ConnectProblem::Kind::SameNode:
                code = "connect_same_node";
                message = "`.connect` of a node to itself " + place +
                          ": it joins nothing, and answers ignore it, as HSPICE does (decks "
                          "`connect_same_node`, `connect_case`" +
                          kit + ")" + line;
                break;
            case ConnectProblem::Kind::TwoPorts:
                level = DiagLevel::Error;
                code = "connect_ports";
                message = ticked(written) + " joins two ports of subckt " + ticked(def_name(def)) +
                          ", which makes the definition repeat a port: HSPICE rejects the deck "
                          "(\"subcircuit definition has duplicate node\", deck "
                          "`connect_two_ports`" +
                          kit + "). Answers still join the two ports into one net";
                break;
            case ConnectProblem::Kind::Hierarchical:
                code = "connect_hier_name";
                message = "`.connect` names " + ticked(p.node) + ", a name with a `.` " + place +
                          ": the HSPICE manual allows only nodes of one level (the main circuit "
                          "or one subckt), and HSPICE joins nothing for " +
                          ticked(written) + " " + place +
                          ", with no message (deck `connect_hier_name`" + kit + ")" + line;
                break;
            case ConnectProblem::Kind::Unused:
                code = "connect_unused";
                message = ticked(written) + " " + place + " names " + ticked(p.node) +
                          ", which no element line and no port of this level uses: HSPICE "
                          "ignores the statement (\"Node " +
                          string(p.node) +
                          " defined in .connect is invalid, the .connect ignored\", decks "
                          "`connect_unused_node`, `connect2_unused_first`, `connect_global`" +
                          kit + "). Answers join nothing";
                break;
            case ConnectProblem::Kind::GroundReplaced:
                level = DiagLevel::Error;
                code = "connect_ground";
                message = ticked(written) + " " + place +
                          " joins ground to a net that keeps the name " + ticked(p.node) +
                          ": HSPICE replaces ground by that node (\"Node 0 is replaced by node "
                          "n\") and rejects the deck (\"No connections on ground node\", decks "
                          "`connect_ground_second`, `connect3_ground_joins_group`" +
                          kit +
                          "). Ground is kept only as the first node of the first statement of "
                          "its net. Answers read the net as ground";
                break;
            }
            add(level, code, std::move(message), item.file, item->node1.line);
        }
    };
    for_each_cell(check);
}

bool Gather::is_reached(const SubcktDef* def) const {
    if (def == nullptr) return session_.root_kind() == RootKind::TopLevel;
    const HierFacts::Definition* known = session_.facts().definition(def);
    return known != nullptr && known->copies != 0;
}

// What HSPICE rejects in the numbers of an analysis line, or reads in a way of its own
void Gather::analyses() {
    using Kind = AnalysisProblem::Kind;
    for (const AnalysisProblem& problem : session_.analyses().problems) {
        if (problem.kind == Kind::BadText) continue; // (the parse gives it)
        add(problem.kind == Kind::Warning ? DiagLevel::Warning : DiagLevel::Error,
            "analysis_values", problem.message, problem.line->file, (*problem.line)->name.line);
    }
}

// The same for an output line or a measure
void Gather::outputs() {
    using Kind = OutputProblem::Kind;
    const bool has_dspf = !session_.line_maps().empty();
    for (const OutputProblem& problem : session_.outputs().problems) {
        // (the parasitic lines of a DSPF have more names)
        if (problem.kind == Kind::BadText || (problem.kind == Kind::UnknownName && has_dspf)) {
            continue;
        }
        add(problem.is_error() ? DiagLevel::Error : DiagLevel::Warning, "output_values",
            problem.message, problem.line->file, problem.line->name().line);
    }
}

// "`M1` in subckt `a`", "3 lines, the first `M1` in subckt `a`"; for a statement with a value
// "`vto` at the top level"
string subject(const ElabProblem& p) {
    const string_view name = p.line != nullptr ? p.line->name() : string_view(p.value);
    string text = p.lines == 1 ? "" : to_string(p.lines) + " lines, the first ";
    if (!name.empty()) text += ticked(name) + " ";
    return text + def_place(p.def);
}

// Which instances have the problem; empty for one that has no other place than its line.
// `copies`: the instances of the definition, null when they are not known
string where(const ElabProblem& p, const Count* copies) {
    const bool one = p.lines == 1;
    if (p.count == 0) {
        const string it = one ? "it" : "them";
        return " (no instance path reaches " + it + ", so HSPICE does not check " + it + ")";
    }
    if (p.path.empty() || (p.line != nullptr && p.path == p.line->name())) return "";
    string text = "first at " + ticked(p.path);
    if (one && p.line != nullptr && copies != nullptr && p.count < *copies) {
        text = "in " + to_string(p.count) + " of the " + to_string(*copies) + " instances of " +
               ticked(def_name(p.def)) + ", " + text;
    }
    return " (" + text + ")";
}

// What is wrong in the circuit, at the first line that has it
void Gather::circuit() {
    using Kind = ElabProblem::Kind;
    for (const ElabProblem& p : session_.circuit().problems) {
        switch (p.kind) {
        case Kind::ParserError:  // (the parse gives it)
        case Kind::Connect:      // `connects` has the nodes of the DSPF files too
        case Kind::Analysis:     // `analyses` and `outputs` have them for each root
        case Kind::Output:
        case Kind::NotInCircuit: // the queries read those lines
            continue;
        default: break;
        }
        const HierFacts::Definition* def = session_.facts().definition(p.def);
        const bool is_known = def == nullptr || def->copies_known;
        // Below a line where the elaboration stops, an instance path can reach a line that the
        // circuit does not
        if (p.count == 0 && !is_known) continue;
        string message = subject(p) + ": ";
        if (p.line != nullptr && !p.value.empty()) message += ticked(p.value) + ": ";
        message += p.message + where(p, def != nullptr && is_known ? &def->copies : nullptr);
        const DiagLevel level = p.is_error && p.count > 0 ? DiagLevel::Error : DiagLevel::Warning;
        add_statement(level, kind_name(p.kind), std::move(message), p.file,
                      Pos{p.at.start, p.at.line});
    }
}

// `a`, `b`, ... and N more
string first_names(const std::vector<string>& names) {
    string shown;
    for (std::size_t k = 0; k < names.size() && k < kShown; ++k) {
        shown += (k == 0 ? "" : ", ") + names[k];
    }
    if (names.size() > kShown) shown += ", ...";
    return shown;
}

void Gather::included_dspf() {
    session_.with_dspf([&](dspf::DspfFiles& files) {
        for (const dspf::IncludedFile& file : files.included_files()) {
            const dspf::IncludedRead& read = *file.read;
            const string& path = file.file->path;
            if (read.stray.count > 0) {
                const std::size_t n = read.stray.count;
                add_at(DiagLevel::Warning, "dspf_device_in_block",
                       counted(n, "R or C line", "R or C lines") +
                           " after a `*|NET` block of this DSPF " + plural(n, "does", "do") +
                           " not connect to the nodes of the block: " +
                           plural(n, "it is", "they are") + " read as " +
                           plural(n, "a device", "devices") +
                           " of the netlist, not as parasitics (an instance section with no "
                           "`* Instance Section` line before it)",
                       Loc{path, read.stray.first_line});
            }
            std::vector<string> big;
            std::uint32_t first_line = 0;
            for (const dspf::IncludedBlock& block : read.blocks) {
                if (!block.net.unchecked) continue;
                if (big.empty()) first_line = block.net.at.line;
                big.push_back(ticked(block.net.name));
            }
            if (!big.empty()) {
                const std::size_t n = big.size();
                add_at(DiagLevel::Warning, "dspf_block_too_large",
                       counted(n, "`*|NET` block", "`*|NET` blocks") + " of this DSPF " +
                           plural(n, "is", "are") + " larger than the " +
                           to_string(dspf::kBlockLimit >> 20) +
                           " MiB that the loader holds for one block (" + first_names(big) +
                           "): " + plural(n, "its", "their") +
                           " R and C lines were counted as parasitics without checking that "
                           "they connect to the net",
                       Loc{path, first_line});
            }
        }
    });
}

// The instance a name was looked for in: `buf` at `xb0`, or the scope
string miss_place(const dspf::NameMiss& miss) {
    const string def = ticked(def_name(miss.def));
    return miss.at.empty() ? def : def + " at " + ticked(miss.at);
}

// Why a name of a DSPF stops below its scope
string miss_text(string_view name, const dspf::NameMiss& miss) {
    const string part = ticked(name.substr(miss.start, miss.end - miss.start));
    switch (miss.why) {
    case dspf::NameMiss::Why::NoElement: break;
    case dspf::NameMiss::Why::NotInstance:
        return part + " in " + miss_place(miss) + " is a " +
               kind_name(miss.line->kind(), miss.line->name()) + ", not an instance";
    case dspf::NameMiss::Why::Unbound:
        return part + " in " + miss_place(miss) + " calls subckt " +
               ticked(miss.line->text(miss.line->subckt_call().subckt)) + " and makes no instance";
    }
    return "no " + part + " in " + miss_place(miss);
}

// Why the pin of a `*|I` record names no terminal of its element
string pin_text(const dspf::RecordMiss& r) {
    const ElementLine& line = *r.line;
    if (line.kind() != RecordKind::SubcktCall) {
        std::vector<string_view> nodes;
        line_nodes(line, nodes);
        const char letter = ascii_lower(line.name().front());
        return "a " + kind_name(line.kind(), line.name()) + " with " + to_string(nodes.size()) +
               " pins; default terminal names " + dspf::terminal_names(line.kind(), letter);
    }
    if (r.binds_to == nullptr) {
        return "it calls subckt " + ticked(line.text(line.subckt_call().subckt)) +
               ", which has no visible definition on this path";
    }
    return "subckt " + ticked(def_name(r.binds_to)) + " has no port " + ticked(r.pin);
}

// HSPICE does not read `MXB0/XI0/MN1` as `XB0/XI0/MN1` (kit `dspf_hier`,
// `hier_device_letter`): the diagnostic says what it would name
string Gather::letter_hint(const dspf::BackAnnotated& ba, const dspf::RecordMiss& r) {
    const string& divider = ba.source.facts.chars.divider;
    const std::size_t first = r.instance.find(divider);
    if (r.miss.start != 0 || first == string::npos || first < 2) return "";
    const string read = r.instance.substr(1);
    string path = ba.target.kind == dspf::Target::Kind::Instance ? ba.target.path : "";
    for (std::size_t from = 0; from <= read.size();) {
        std::size_t cut = read.find(divider, from);
        if (cut == string::npos) cut = read.size();
        path += (path.empty() ? "" : ".") + ascii_lower(read.substr(from, cut - from));
        from = cut + divider.size();
    }
    const SubcktDef* root =
        ba.target.kind == dspf::Target::Kind::Def ? ba.target.def : session_.root();
    FoundPath found;
    PathError error;
    if (!paths_.find(root, path, PathWant::Element, found, error) || found.element == nullptr) {
        return "";
    }
    return ", and HSPICE does not read the path without its letter as " + ticked(read);
}

void Gather::sim_dspf() {
    session_.with_dspf([&](dspf::DspfFiles& files) {
        for (const dspf::BackAnnotated& ba : files.back_annotated()) {
            const dspf::SimDspfOption& option = ba.option;
            const SourceFile* in = option.in;
            const std::uint32_t line = option.pos.line;
            const string file = ticked(option.file);
            switch (ba.status) {
            case dspf::BackAnnotated::Status::FileMissing:
                add(DiagLevel::Warning, "dspf_file_missing",
                    "`.option sim_dspf` names " + file + ", which cannot be read (looked for " +
                        ticked(ba.path) + "): its parasitics are not given",
                    in, line);
                continue;
            case dspf::BackAnnotated::Status::ScopeUnknown:
                add(DiagLevel::Warning, "dspf_scope_unknown",
                    "`.option sim_dspf` scope " + ticked(option.scope) +
                        " names no subckt and no instance (HSPICE: \"Wrong instance or subckt "
                        "name\"): the parasitics of " +
                        file + " are not given",
                    in, line);
                continue;
            case dspf::BackAnnotated::Status::ReadFailed:
                add(DiagLevel::Warning, "dspf_read_failed",
                    "`.option sim_dspf` file " + file + " was not read to its end (" +
                        ba.error.text() + "): its parasitics are not given" +
                        (ba.error.changed ? "; load the deck again" : ""),
                    in, line);
                continue;
            case dspf::BackAnnotated::Status::Read: break;
            }
            const string scope = ticked(def_name(ba.target.def));
            std::vector<string> unmatched, instance_missing, net_missing;
            for (std::size_t k = 0; k < ba.fits.size(); ++k) {
                const dspf::BlockFit& fit = ba.fits[k];
                const string& name = ba.blocks[k].name;
                switch (fit.kind) {
                case dspf::BlockFit::Kind::Unmatched: unmatched.push_back(ticked(name)); break;
                case dspf::BlockFit::Kind::InstanceMissing:
                    instance_missing.push_back(ticked(name) + " (" +
                                               miss_text(name, ba.misses[fit.miss]) + ")");
                    break;
                case dspf::BlockFit::Kind::NetMissing: {
                    const dspf::InstanceBelow& below = ba.below[fit.instance];
                    net_missing.push_back(
                        ticked(name) + " (no net " + ticked(string_view(name).substr(fit.net_at)) +
                        " in " + ticked(def_name(below.def)) + " at " + ticked(below.path) + ")");
                    break;
                }
                default: break;
                }
            }
            std::vector<string> records_missing, devices_missing, pins_unknown;
            for (const dspf::RecordMiss& r : ba.record_misses) {
                switch (r.kind) {
                case dspf::RecordMiss::Kind::InstanceMissing:
                case dspf::RecordMiss::Kind::DeviceMissing: {
                    std::vector<string>& names = r.kind == dspf::RecordMiss::Kind::DeviceMissing
                                                     ? devices_missing
                                                     : records_missing;
                    names.emplace_back(); // all are counted, the first are shown
                    if (names.size() > kShown) break;
                    names.back() = ticked(r.instance) + " of `*|NET " + ba.blocks[r.block].name +
                                   "` (" + miss_text(r.instance, r.miss) + letter_hint(ba, r) +
                                   ")";
                    break;
                }
                case dspf::RecordMiss::Kind::PinUnknown:
                    pins_unknown.push_back(
                        ticked(r.instance + ba.source.facts.chars.delimiter + r.pin) + " (" +
                        pin_text(r) + ")");
                    break;
                }
            }
            if (!unmatched.empty()) {
                add(DiagLevel::Warning, "dspf_net_unmatched",
                    to_string(unmatched.size()) + " of the " + to_string(ba.blocks.size()) +
                        " `*|NET` blocks of " + file + " name no net of " + scope + " (" +
                        first_names(unmatched) +
                        "): they give no parasitics (HSPICE: \"no match for net\")",
                    in, line);
            }
            const char* kNotExpanded =
                "HSPICE does not expand the `*|NET` block that holds such a record (HSPICE: "
                "\"netlist missing instance\"): its net gets none of the R and C of the block, "
                "only the total capacitance of its `*|NET` line as one capacitor";
            if (!instance_missing.empty() || !records_missing.empty()) {
                std::vector<string> names = instance_missing;
                names.insert(names.end(), records_missing.begin(), records_missing.end());
                string what;
                if (!instance_missing.empty()) {
                    what = counted(instance_missing.size(), "`*|NET` block", "`*|NET` blocks");
                }
                if (!records_missing.empty()) {
                    what += (what.empty() ? "" : " and ") +
                            counted(records_missing.size(), "`*|I` record", "`*|I` records");
                }
                string after = records_missing.empty() ? ": they give no parasitics"
                               : instance_missing.empty()
                                   ? string(": ") + kNotExpanded
                                   : string(": the blocks give no parasitics, and ") + kNotExpanded;
                add(DiagLevel::Warning, "dspf_path_instance_missing",
                    what + " of " + file + " " + plural(names.size(), "names", "name") +
                        " a path through an instance that " + scope +
                        " does not have below it: " + first_names(names) + after,
                    in, line);
            }
            if (!net_missing.empty()) {
                add(DiagLevel::Warning, "dspf_path_net_missing",
                    counted(net_missing.size(), "`*|NET` block", "`*|NET` blocks") + " of " + file +
                        " " + plural(net_missing.size(), "names", "name") +
                        " a net that the instance at the end of the path does not have: " +
                        first_names(net_missing) + ": they give no parasitics",
                    in, line);
            }
            if (!devices_missing.empty()) {
                add(DiagLevel::Warning, "dspf_device_missing",
                    counted(devices_missing.size(), "`*|I` record", "`*|I` records") + " of " +
                        file + " " + plural(devices_missing.size(), "names", "name") +
                        " an element that is not in the instance of the path: " +
                        first_names(devices_missing) + ": " + kNotExpanded,
                    in, line);
            }
            if (!pins_unknown.empty()) {
                add(DiagLevel::Warning, "dspf_pin_unknown",
                    counted(pins_unknown.size(), "`*|I` record", "`*|I` records") + " of " + file +
                        " " + plural(pins_unknown.size(), "names", "name") +
                        " a pin that is no terminal of the element (HSPICE's default terminal "
                        "names of `.option BA_TERMINAL`, or a port of an `X` line): " +
                        first_names(pins_unknown) +
                        ": the pins are not matched. HSPICE expands the net all the same, with "
                        "no message",
                    in, line);
            }
            std::vector<string> big;
            for (const dspf::DspfNet& net : ba.blocks) {
                if (net.unchecked) big.push_back(ticked(net.name));
            }
            if (!big.empty()) {
                add(DiagLevel::Warning, "dspf_block_too_large",
                    counted(big.size(), "`*|NET` block", "`*|NET` blocks") + " of " + file + " " +
                        plural(big.size(), "is", "are") + " larger than the " +
                        to_string(dspf::kBlockLimit >> 20) +
                        " MiB that the loader holds for one block (" + first_names(big) +
                        "): their R and C lines were counted as parasitics without checking "
                        "that they connect to the net",
                    in, line);
            }
        }
    });
}

} // namespace

std::vector<Diag> load_diagnostics(const Session& session) {
    Gather gather(session);
    // The lines of the deck, in reading order
    gather.title_line();
    gather.netlist();
    gather.file_notes();
    gather.lib_overrides();
    gather.commands();
    gather.analyses();
    gather.outputs();
    gather.parhier_values();
    gather.alter_blocks();
    gather.connects();
    gather.circuit();
    gather.sort_read();
    // The DSPF files
    gather.included_dspf();
    gather.sim_dspf();
    return gather.take();
}

const char* level_name(DiagLevel level) {
    switch (level) {
    case DiagLevel::Error: return "error";
    case DiagLevel::Warning: return "warning";
    case DiagLevel::Info: return "info";
    }
    return "";
}

bool read_level(string_view text, DiagLevel& level, QueryError& error) {
    const string name = ascii_lower(trim(text));
    if (name == "error") {
        level = DiagLevel::Error;
    } else if (name == "warning") {
        level = DiagLevel::Warning;
    } else if (name == "info") {
        level = DiagLevel::Info;
    } else {
        return bad_argument(error, "level `" + string(text) +
                                       "` is not one of `error`, `warning`, `info`");
    }
    return true;
}

bool diagnostics(const Session& session, const DiagLevel* level, const Page& page,
                 Paged<DiagnosticRow>& answer, QueryError& error) {
    std::vector<DiagnosticRow> rows;
    for (const Diag& d : session.diagnostics()) {
        if (level != nullptr && d.level != *level) continue;
        DiagnosticRow row;
        row.level = level_name(d.level);
        row.code = d.code;
        row.message = d.message;
        row.has_loc = d.has_loc;
        row.loc = d.loc;
        rows.push_back(std::move(row));
    }
    return page_of(std::move(rows), page, answer, error);
}

} // namespace spice::query
