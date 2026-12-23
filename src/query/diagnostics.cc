// The diagnostics of a load, gathered from the parse, the netlist build, the
// hierarchy facts and the DSPF files.
#include "query/diagnostics.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <tuple>
#include <utility>

#include "dspf/format/scanner.h"
#include "dspf/terminal.h"
#include "elab/value_checks.h"
#include "hier/path.h"
#include "hier/roots.h"
#include "netlist/level_nets.h"
#include "netlist/level_walk.h"
#include "query/doc_order.h"
#include "query/duplicates.h"
#include "query/multiplier.h"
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
    void parhier_values();
    void alter_blocks();
    // Sorts what was gathered in reading order, and drops repeats (a file
    // read twice)
    void sort_read();
    void connects();
    void duplicates();
    void multipliers();
    void unresolved();
    void missing_models();
    // The M lines with more than 7 nodes, sorted with the parse errors
    void mosfet_nodes();
    // The other values that HSPICE rejects (elab/value_checks.h)
    void rejected_values();
    // `refused`: the X lines that the walk does not go below (Recursive,
    // TooDeep), else the other problems
    void problems(bool refused);
    void included_dspf();
    void sim_dspf();

    std::vector<Diag> take() { return std::move(diags_); }

  private:
    // The lines that name one thing which the deck does not define: those on
    // instance paths, or all of them when no instance path reaches one
    struct Missing {
        std::size_t lines = 0;
        bool reached = false;
        const ElementLine* first = nullptr; // in reading order
        const SubcktDef* owner = nullptr;   // where `first` is written; null: the top level
        DocOrder::Key key;                  // of `first`
    };
    // Adds `lines` lines, of which `line` is the first. True when `line` is now
    // the first of `row`.
    bool add_lines(Missing& row, std::size_t lines, bool reached, const ElementLine& line,
                   const SubcktDef* owner) const;
    // "`x1` in subckt `a`", or "3 `X` lines, the first `x1` in subckt `a`"
    static string lines_text(const Missing& row);
    static string not_reached_text(const Missing& row);
    // Adds the diagnostic of `row` at its first line
    void add_missing(DiagLevel level, const char* code, string message, const Missing& row);

    void add(DiagLevel level, const char* code, string message, const SourceFile* file = nullptr,
             std::uint32_t line = 0);
    void add_at(DiagLevel level, const char* code, string message, Loc loc);
    // `message` and the line of the statement at `pos` of `file`
    void add_statement(DiagLevel level, const char* code, string message, const SourceFile* file,
                       Pos pos);
    // For a record path that names no instance with its first name: what it
    // would name without its first letter (`MXB0/XI0/MN1`), or empty
    string letter_hint(const dspf::BackAnnotated& ba, const dspf::RecordMiss& r);
    string cycle_chain(const HierFacts::Problem& p);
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
    PathFinder paths_; // for the messages that name what is on a path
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
        return "The rest of the file is protected and was not parsed";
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
            for (const ProtectedRegion& region : scope.protected_regions) {
                add(DiagLevel::Warning, "protected_region",
                    "lines " + to_string(region.first_line) + "-" + to_string(region.last_line) +
                        " of " + f.path +
                        ": protected (`.prot`), not parsed; definitions, elements and counts "
                        "inside are missing",
                    &f, region.first_line);
            }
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

} // namespace

Callee callee_of(const Session& session, CardFinder& cards, const HierFacts::XLine& x) {
    const WrittenPath path(session.netlist().top, session.top().active.branches, x.owner);
    return cards.callee(session.netlist(), path.levels(), *x.line);
}

namespace {

// The commands of every level and run as written that no query reads, one
// note for each command at its first line
void Gather::commands() {
    static constexpr string_view kNotRead[] = {"print", "probe", "meas",  "measure", "hdl",
                                               "save",  "tf",    "noise", "sens",    "four"};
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

// The element lines whose name an earlier line of their level has
void Gather::duplicates() {
    auto check = [&](const SubcktDef* def, const Level& level) {
        const bool reached = is_reached(def);
        for (const DuplicateName& dup : duplicate_names(level)) {
            const ElementLine& first = *dup.first;
            // shorter than `def_place`: a file included twice gives one for each line
            string message =
                ticked(dup.line->name()) +
                (def == nullptr ? " at the top level" : " in " + ticked(def_name(def)));
            if (first.file == dup.line->file && first.record.index == dup.line->record.index &&
                first.scope == dup.line->scope) {
                // HSPICE reads a file again at each `.include` of it (golden `inc_twice`)
                message += " is read twice, as its file is included twice";
            } else {
                message += " repeats the name of line " + to_string(first.name_span().line);
                if (first.file != dup.line->file) message += " of " + first.file->path;
            }
            DiagLevel diag_level = DiagLevel::Warning;
            if (!reached) {
                message += "; no instance path reaches it, so HSPICE runs the deck";
            } else if (dup.in_branch) {
                message += ": a line of the two is in an `.if` branch; HSPICE rejects the deck "
                           "when one instance reads both";
            } else {
                diag_level = DiagLevel::Error;
                message += ": HSPICE rejects the deck (golden `elem_dup_name`)";
            }
            add(diag_level, "duplicate_element", std::move(message), dup.line->file,
                dup.line->name_span().line);
        }
    };
    for_each_cell(check);
}

// The element and `X` lines with `m` <= 0 (query/multiplier.h)
void Gather::multipliers() {
    auto check = [&](const SubcktDef* def, const Level& level) {
        const bool reached = is_reached(def);
        auto each = [&](const ElementLine& line, bool) {
            string m;
            if (!m_not_positive(line, m)) return;
            string message = ticked(line.name()) + " " + def_place(def) + " has `m=" + m +
                             "`: HSPICE rejects an element or `X` line whose multiplier is zero "
                             "or less (\"Multiplication factor(M) ... cannot be < or = zero\", "
                             "golden `elem_m_zero`, `hier_m_zero`)";
            if (reached) {
                message += ". The counts still count it once per instance";
            } else {
                message += ", but only on an instance path, and no instance path from the root "
                           "reaches this line, so HSPICE runs the deck (golden "
                           "`elem_m_zero_unused`)";
            }
            add(reached ? DiagLevel::Error : DiagLevel::Warning, "m_not_positive",
                std::move(message), line.file, line.name_span().line);
        };
        for_each_written(level, &Level::elements, &BlockPlace::elements, each);
    };
    for_each_cell(check);
}

bool Gather::add_lines(Missing& row, std::size_t lines, bool reached, const ElementLine& line,
                       const SubcktDef* owner) const {
    if (row.reached && !reached) return false;
    if (reached && !row.reached) row = Missing{};
    const DocOrder::Key key = order_.key(line.file, line.name_span().line);
    const bool is_first = row.lines == 0 || key < row.key;
    if (is_first) row = Missing{row.lines, reached, &line, owner, key};
    row.lines += lines;
    return is_first;
}

string Gather::lines_text(const Missing& row) {
    const string first = ticked(row.first->name()) + " " + def_place(row.owner);
    if (row.lines == 1) return first;
    const auto letter = static_cast<unsigned char>(row.first->name().front());
    return to_string(row.lines) + " `" + static_cast<char>(std::toupper(letter)) +
           "` lines, the first " + first;
}

string Gather::not_reached_text(const Missing& row) {
    const bool one = row.lines == 1;
    return string(". No instance path from the root reaches the ") + (one ? "line" : "lines") +
           ", so HSPICE does not check " + (one ? "it" : "them");
}

void Gather::add_missing(DiagLevel level, const char* code, string message, const Missing& row) {
    add(level, code, std::move(message), row.first->file, row.first->name_span().line);
}

// The X lines with no definition to bind to. One row for each name that they
// call: a deck without its cell library has thousands of such lines.
void Gather::unresolved() {
    struct Row {
        Missing lines;
        Callee callee;   // what the first line can call
        Count count = 0; // with one line: the instances that read it with no definition
    };
    std::vector<Row> rows;
    std::map<std::pair<Callee::Kind, string>, std::size_t> known; // by the name in lower case
    CardFinder cards;
    for (const HierFacts::XLine& x : session_.facts().x_lines) {
        for (const HierFacts::Binding& binding : x.bindings) {
            if (binding.def != nullptr) continue;
            const Callee callee = callee_of(session_, cards, x);
            string name = subckt_key(x.line->text(x.line->subckt_call().subckt));
            const auto [at, is_new] =
                known.emplace(std::pair(callee.kind, std::move(name)), rows.size());
            if (is_new) rows.emplace_back();
            Row& row = rows[at->second];
            if (add_lines(row.lines, 1, binding.count > 0, *x.line, x.owner)) row.callee = callee;
            row.count = binding.count;
        }
    }
    std::stable_sort(rows.begin(), rows.end(),
                     [](const Row& a, const Row& b) { return a.lines.key < b.lines.key; });
    for (const Row& row : rows) {
        const ElementLine& line = *row.lines.first;
        const SubcktDef* in = row.lines.owner;
        const bool one = row.lines.lines == 1;
        const string callee = ticked(line.text(line.subckt_call().subckt));
        DiagLevel level = DiagLevel::Warning;
        string message = lines_text(row.lines) + (one ? " calls " : ", call ");
        if (row.callee.kind == Callee::Kind::ModelType) {
            const Item<Model>& card = *row.callee.card;
            message += callee + ": no subckt; can be Verilog-A (`.model` type `" +
                       ascii_lower(card.text(card->type_text)) + "`)";
        } else if (row.callee.kind == Callee::Kind::Hdl) {
            message += callee + ": no subckt; can be Verilog-A (`.hdl` line)";
        } else {
            message += "subckt " + callee + ", which has no visible definition";
            // On some of the instance paths of its definition only (golden
            // `hier_unres_in_subckt`)
            const HierFacts::Definition* owner =
                in == nullptr ? nullptr : session_.facts().definition(in);
            if (one && row.lines.reached && owner != nullptr && owner->copies_known &&
                row.count < owner->copies) {
                message += " on " + to_string(row.count) + " of the " + to_string(owner->copies) +
                           " instance paths of " + ticked(qualified_name(*in));
            }
            if (row.callee.kind == Callee::Kind::Protected) {
                message += ": a `.prot` region, which is not parsed, can define it (golden "
                           "`prot_subckt`: HSPICE runs the deck)";
            } else if (row.lines.reached) {
                level = DiagLevel::Error;
                message += ": HSPICE rejects the deck";
            } else {
                message += string(" where ") + (one ? "it is" : "they are") + " written" +
                           not_reached_text(row.lines);
            }
        }
        add_missing(level, "unresolved_subckt", std::move(message), row.lines);
    }
}

// Whether an error can hide the definition of a name: of a statement with one of these the
// netlist has all, or the statement defines none
bool can_hide_a_name(DiagnosticKind kind) {
    switch (kind) {
    case DiagnosticKind::ReservedName:
    case DiagnosticKind::FuncNoArgs:
    case DiagnosticKind::DataRows:
    case DiagnosticKind::DuplicatePort:
    case DiagnosticKind::DuplicateSubckt:
    case DiagnosticKind::DuplicateModel:
    case DiagnosticKind::DuplicateData:
    case DiagnosticKind::UnreadAnalysis:
    case DiagnosticKind::AnalysisInSubckt: return false;
    default: return true;
    }
}

// Whether a definition can be missing: a statement skipped, a file not read
// or a `.prot` region, which is not parsed
bool names_may_be_missing(const Session& session) {
    for (const NetlistDiagnostic& nd : session.netlist().diagnostics) {
        if (!nd.diagnostic.is_warning() && can_hide_a_name(nd.diagnostic.kind)) return true;
    }
    return session.netlist().has_protected;
}

// What HSPICE rejects in the numbers of an analysis line, or reads in a way of its own
void Gather::analyses() {
    using Kind = AnalysisProblem::Kind;
    const bool names = !names_may_be_missing(session_);
    for (const AnalysisProblem& problem : session_.analyses().problems) {
        if (problem.kind == Kind::BadText || (problem.kind == Kind::UnknownName && !names)) {
            continue;
        }
        add(problem.kind == Kind::Warning ? DiagLevel::Warning : DiagLevel::Error,
            "analysis_values", problem.message, problem.line->file, (*problem.line)->name.line);
    }
}

// The lines with a model that has no card they can use: one row for each name
void Gather::missing_models() {
    struct Row {
        Missing lines;
        MissingCard what; // on the first line
    };
    std::vector<Row> rows;
    using Key = std::tuple<RecordKind, const Item<Model>*, string>;
    std::map<Key, std::size_t> known; // by the name in lower case
    for (const HierFacts::MissingModel& found : session_.facts().missing_models) {
        Key key{found.line->kind(), found.what.card, ascii_lower(found.what.model)};
        const auto [at, is_new] = known.emplace(std::move(key), rows.size());
        if (is_new) rows.emplace_back();
        Row& row = rows[at->second];
        if (add_lines(row.lines, found.lines, found.reached, *found.line, found.owner)) {
            row.what = found.what;
        }
    }
    std::stable_sort(rows.begin(), rows.end(),
                     [](const Row& a, const Row& b) { return a.lines.key < b.lines.key; });
    const bool not_all_read = names_may_be_missing(session_);
    for (const Row& row : rows) {
        const RecordKind kind = row.lines.first->kind();
        const bool no_card = row.what.card == nullptr;
        DiagLevel level = DiagLevel::Error;
        string message = lines_text(row.lines) + ": " + missing_card_message(kind, row.what);
        if (!row.lines.reached) {
            level = DiagLevel::Warning;
            message += not_reached_text(row.lines);
        } else if (no_card && session_.netlist().has_protected) {
            level = DiagLevel::Warning;
            message += "; a `.prot` region, which is not parsed, can have it";
        } else if (no_card && not_all_read) {
            message += "; a file or a statement that could not be read can define it";
        } else if (no_card && (kind == RecordKind::Resistor || kind == RecordKind::Capacitor ||
                               kind == RecordKind::Inductor)) {
            message += ": HSPICE rejects the deck (\"Undefined parameter or function "
                       "definition\", golden `unquoted_space`)";
        }
        add_missing(level, "unresolved_model", std::move(message), row.lines);
    }
}

// HSPICE stops at the line (golden/NOTES.md, "The words before the model
// name of a MOSFET")
void Gather::mosfet_nodes() {
    for (const HierFacts::Rejected& r : session_.facts().rejected) {
        if (r.what.kind != RejectedValue::Kind::MosfetNodes) continue;
        const ElementLine& line = *r.line;
        const Span name = line.name_span();
        add(DiagLevel::Error, "node_count",
            "a MOSFET needs 3 to 7 nodes before its model name, but this line has " +
                to_string(r.what.nodes) + ". Line: `" + line_at(line.file->text, name.start) +
                "`",
            line.file, name.line);
    }
}

void Gather::rejected_values() {
    // A name is undefined only when every definition was read
    const bool names = !names_may_be_missing(session_);
    if (names) {
        for (const UndefinedTopParam& found : session_.facts().undefined_top_params) {
            const RejectedValue& p = found.problem;
            add(DiagLevel::Error, "undefined_param",
                "top-level `.param " + p.value + "` uses " + ticked(p.name) +
                    ", which no top-level `.param` defines: HSPICE evaluates a top-level "
                    "`.param` at the top level, used or not, and rejects the deck (\"Undefined "
                    "parameter or function definition\", golden `pe_scope_global`, "
                    "`param_undef_unused`)",
                found.param->file, (*found.param)->key.line);
        }
    }
    for (const StatisticalCall& call : session_.facts().statistical_calls) {
        add(DiagLevel::Error, "statistical_in_param", call.message(), call.origin.file,
            call.origin.key.line);
    }
    for (const HierFacts::Rejected& r : session_.facts().rejected) {
        const RejectedValue& p = r.what;
        const ElementLine& line = *r.line;
        const string place = ticked(line.name()) + " " + def_place(r.owner);
        const char* code = "";
        string message;
        switch (p.kind) {
        case RejectedValue::Kind::Undefined:
            if (!names) continue;
            code = "undefined_param";
            message = place + " uses " + ticked(p.name) +
                      ", which no `.param`, subckt default or `X`-line override on its instance "
                      "path defines";
            message += ": HSPICE rejects the deck (\"Undefined parameter or function "
                       "definition\", golden `unquoted_space`)";
            break;
        case RejectedValue::Kind::Statistical:
            code = "statistical_in_element";
            message = place + " calls `" + p.name + "()` in " + ticked(p.value) + " = " +
                      ticked(p.text) +
                      ": HSPICE rejects a statistical function directly in an element "
                      "expression (\"cannot be defined in expressions directly\", golden "
                      "`stat_direct`, `stat_in_mos`); it belongs in a `.param`";
            break;
        case RejectedValue::Kind::OverrideSelf:
            if (!names) continue;
            code = "override_self";
            message = place + " overrides " + ticked(p.value) + " with " + ticked(p.text) +
                      ", which uses " + ticked(p.value) + " itself, and " +
                      (r.owner == nullptr ? "no top-level `.param`"
                                          : "no level above the new instance") +
                      " defines " + ticked(p.value) +
                      ": HSPICE rejects the deck (\"cannot redefine parameter to itself\", "
                      "golden `ovr_self_global`)";
            break;
        case RejectedValue::Kind::NameThenModel:
            code = "name_then_model";
            message = place + ": " + ticked(p.value) + " is followed by the model name " +
                      ticked(p.name) + ": HSPICE reads " + ticked(p.value) +
                      " as a third node and rejects the deck (golden `res_value_model`, "
                      "`res_name_model`)";
            break;
        case RejectedValue::Kind::InductorLevel:
            code = "inductor_model_level";
            message = place + " uses the model " + ticked(p.name) +
                      ", an `l` card whose `level` is not 3 (the last `level` key counts): "
                      "HSPICE rejects the deck (\"is not for L_element, its level must be 3\", "
                      "golden `ind_model_nolevel`, `ind_level_twice`)";
            break;
        case RejectedValue::Kind::MosfetNodes: continue;
        }
        add(DiagLevel::Error, code, std::move(message), line.file, line.name_span().line);
    }
}

// The calls from the outer instance of `p.binds_to` to the X line of `p`,
// as "`aa` (`xb`) -> `bb` (`xa`) -> `aa`"; empty when the path is not found
string Gather::cycle_chain(const HierFacts::Problem& p) {
    FoundPath found;
    PathError error;
    if (!paths_.find(session_.root(), p.path, PathWant::Element, found, error)) return "";
    std::size_t from = found.steps.size();
    for (std::size_t k = found.root_levels; k < found.steps.size(); ++k) {
        if (found.steps[k].def == p.binds_to) from = k;
    }
    if (from >= found.steps.size()) return "";
    string chain;
    for (std::size_t k = from; k < found.steps.size(); ++k) {
        const ElementLine* call = k + 1 < found.steps.size() ? found.steps[k + 1].line : p.line;
        chain += ticked(def_name(found.steps[k].def)) + " (" + ticked(call->name()) + ") -> ";
    }
    return chain + ticked(def_name(p.binds_to));
}

void Gather::problems(bool refused) {
    const HierFacts& facts = session_.facts();
    auto report = [&](const HierFacts::Problem& p, bool reached) {
        const SelectError& e = p.error;
        if ((e.kind == SelectError::Kind::Recursive || e.kind == SelectError::Kind::TooDeep) !=
            refused) {
            return;
        }
        const char* code = "";
        string message;
        if (p.line != nullptr) {
            message = ticked(p.line->name()) + " " + def_place(p.owner) + " ";
        }
        switch (e.kind) {
        case SelectError::Kind::Recursive:
            code = "subckt_cycle";
            message +=
                "calls subckt " + ticked(def_name(p.binds_to)) + ", inside an instance of it";
            if (reached) {
                const string chain = cycle_chain(p);
                if (!chain.empty()) message += " (" + chain + ")";
            }
            message += ": HSPICE rejects a deck where an instance "
                       "path goes through a cycle (\"defined recursively\"). The copies of the "
                       "definitions below this line are not known";
            break;
        case SelectError::Kind::TooDeep:
            code = "hierarchy_too_deep";
            message += "calls subckt " + ticked(def_name(p.binds_to)) + " below " +
                       to_string(kMaxHierarchyDepth) +
                       " levels of instances: the walk does not go in, so the copies of the "
                       "definitions below this line are not known";
            break;
        case SelectError::Kind::NodeCount:
            code = "port_count_mismatch";
            message += "has " + to_string(e.count) + " nodes, but subckt " +
                       ticked(def_name(p.binds_to)) + " has " + to_string(e.ports) +
                       " ports: HSPICE rejects the deck. The instance is not counted";
            break;
        case SelectError::Kind::Condition:
            code = "if_condition";
            message += "the `.if` condition `" + e.name + "` " + def_place(p.owner) +
                       " cannot be computed (" + e.error.message() +
                       "): HSPICE stops there, and the block gives no statements";
            break;
        default:
            code = "hierarchy_problem";
            message += e.message();
            break;
        }
        const DiagLevel level = reached ? DiagLevel::Error : DiagLevel::Warning;
        if (p.line == nullptr) {
            // A condition: its path is that of the instance, then `if`
            const string_view path = string_view(p.path).substr(0, p.path.rfind('.') + 1);
            if (reached && !path.empty()) {
                message +=
                    " (first in the instance `" + string(path.substr(0, path.size() - 1)) + "`)";
            } else if (!reached) {
                message += ". No instance path from the root reaches it, so HSPICE runs the deck";
            }
            return add(level, code, std::move(message), e.block->file, e.block->pos.line);
        }
        message += reached ? " (first at `" + p.path + "`)"
                           : ". No instance path from the root reaches it, so HSPICE runs the "
                             "deck";
        add(level, code, std::move(message), p.line->file, p.line->name_span().line);
    };
    for (const HierFacts::Problem& p : facts.problems) {
        if (p.count > 0) report(p, true);
    }
    for (const HierFacts::Problem& p : facts.unreached_problems) {
        // Below a line that the walk refuses, a path from the root can reach
        // the line: the problem met there is not known to be reached or not
        const HierFacts::Definition* owner =
            p.owner == nullptr ? nullptr : facts.definition(p.owner);
        if (owner != nullptr && !owner->copies_known) continue;
        report(p, false);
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
    // What the load reads, in reading order
    gather.title_line();
    gather.netlist();
    gather.file_notes();
    gather.lib_overrides();
    gather.commands();
    gather.analyses();
    gather.parhier_values();
    gather.alter_blocks();
    gather.connects();
    gather.mosfet_nodes();
    gather.sort_read();
    // The lines on instance paths, then the DSPF files
    gather.multipliers();
    gather.duplicates();
    gather.problems(true);
    gather.unresolved();
    gather.missing_models();
    gather.problems(false);
    gather.rejected_values();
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
