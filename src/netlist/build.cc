// Builds the netlist of a deck: the walk of its files, `.subckt` bodies,
// `.if` blocks and `.alter` runs.
//
// The statements that are not in the netlist (in a block nested too deep,
// after an `.alter` line that an include brings into a `.subckt` body)
// report no diagnostics.
#include <algorithm>
#include <limits>
#include <string>
#include <unordered_map>
#include <utility>

#include "messages.h"
#include "netlist/level_walk.h"
#include "parse/body.h"
#include "spice/netlist.h"
#include "text/chars.h"
#include "text/command_names.h"

namespace spice {

namespace {

using std::string_view;

constexpr std::size_t kEndOfText = std::numeric_limits<std::size_t>::max(); // of any file

// Where the statements go: a level, or the last branch of its innermost
// open `.if` block. A block can open in one file and close in another, so a
// Target goes through the includes. Each `.subckt` body has its own.
struct Target {
    Level* level = nullptr;
    std::vector<IfBlock*> open; // the open blocks, the outermost first
    std::size_t deep = 0;       // the open blocks that are nested too deep: not kept

    Level& current() { return open.empty() ? *level : open.back()->branches.back().level; }
};

// A file or a `.subckt` body while it is read
struct Reading {
    Reading(const SourceFile& file, const Scope& scope) : file(&file), scope(&scope) {
        diagnostics.reserve(scope.diagnostics.size());
        for (const Diagnostic& d : scope.diagnostics) diagnostics.push_back(&d);
        std::stable_sort(diagnostics.begin(), diagnostics.end(),
                         [](const Diagnostic* a, const Diagnostic* b) {
                             return a->pos.start < b->pos.start;
                         });
    }

    const SourceFile* file;
    const Scope* scope;
    std::size_t next = 0;                       // in `scope->order`
    std::vector<const Diagnostic*> diagnostics; // by place
    std::size_t reported = 0;                   // how many of them
};

// Whether the netlist can lack the definition of a name after this error. An element line defines
// none. The statements with the errors below are in the netlist, or define none.
bool can_hide_a_name(const Diagnostic& error) {
    if (error.kept == Diagnostic::Kept::Nodes) return false;
    switch (error.kind) {
    case DiagnosticKind::Braces:
    case DiagnosticKind::BracesOutput:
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

std::size_t total_text(const Deck& deck) {
    std::size_t total = 0;
    for (const auto& file : deck.files) total += file->text.size();
    return total;
}

class Builder {
  public:
    Builder(const Deck& deck, Netlist& netlist)
        : deck_(deck), netlist_(netlist), room_(total_text(deck) * 16 + (std::size_t{1} << 30)) {}

    // The top files `tops` (indexes in Deck::files), in order. The `.alter`
    // runs and the open blocks of each one end with it.
    void run(const std::vector<std::uint32_t>& tops) {
        for (std::uint32_t top : tops) {
            const SourceFile& file = *deck_.files[top];
            Target to;
            to.level = &netlist_.top;
            to.level->files.push_back(&file);
            reading_.push_back(top);
            scope(file, file.root, to, 0);
            reading_.pop_back();
            // The error of an open block is at the `.end` line.
            Pos end;
            if (file.has_after_end) end = Pos{file.after_end.start, file.after_end.line};
            close_all(to, end, file);
        }
        check_names(netlist_.top);
        // The levels move no more.
        link_parents(netlist_.top, nullptr);
        for (Level& run : netlist_.alters) link_parents(run, nullptr);
    }

  private:
    void report(const SourceFile& file, Diagnostic diagnostic, Pos pos) {
        diagnostic.pos = pos;
        report(file, diagnostic);
    }
    void report(const SourceFile& file, const Diagnostic& diagnostic) {
        if (!diagnostic.is_warning()) {
            netlist_.has_errors = true;
            if (can_hide_a_name(diagnostic)) netlist_.has_unread = true;
        }
        netlist_.diagnostics.push_back(NetlistDiagnostic{&file, diagnostic});
    }

    // Adds the statements of `scope` (a file or a `.subckt` body) to `to`, with
    // those of the files that it includes. `depth`: the `.subckt` bodies around
    // it, across includes. A chain of includes can be long, so the open files
    // are in a list, and only a `.subckt` body takes stack.
    void scope(const SourceFile& file, const Scope& scope, Target& to, std::size_t depth) {
        std::vector<Reading> open;
        open.emplace_back(file, scope);
        for (;;) {
            const SourceFile* included = read_on(open.back(), to, depth);
            if (included != nullptr) {
                open.emplace_back(*included, included->root);
                continue;
            }
            open.pop_back();
            if (open.empty()) return;
            reading_.pop_back();
        }
    }

    // Reports the diagnostics before the line at `line_start`, which can bring
    // others in or change whether the statements are kept
    void report_before(Reading& at, const Target& to, std::size_t line_start) {
        for (; at.reported < at.diagnostics.size(); ++at.reported) {
            const Diagnostic& diagnostic = *at.diagnostics[at.reported];
            if (diagnostic.pos.start >= line_start) return;
            if (to.deep == 0) report(*at.file, diagnostic);
        }
    }

    // Reads on in `at`, up to an include line whose file is to be read next:
    // that file, or null at the end of `at`
    const SourceFile* read_on(Reading& at, Target& to, std::size_t depth) {
        const SourceFile& file = *at.file;
        const Scope& scope = *at.scope;
        while (at.next < scope.order.size()) {
            const Record record = scope.order[at.next++];
            const std::uint32_t i = record.index;
            if (record.kind == RecordKind::CondLine) {
                report_before(at, to, scope.cond_lines[i].pos.start);
                cond_line(file, scope.cond_lines[i], to, depth);
                continue;
            }
            if (record.kind == RecordKind::Alter) {
                const Pos pos = scope.alters[i].pos;
                report_before(at, to, pos.start);
                // HSPICE stops at an `.alter` line in an `.if` block.
                close_all(to, pos, file);
                if (depth > 0) {
                    // An include brings it into a `.subckt` body: the rest of
                    // the file is not read.
                    report(file, messages::alter_in_included_subckt(), pos);
                    return nullptr;
                }
                // The statements after it, up to the next one, are its run.
                netlist_.alters.emplace_back();
                netlist_.alter_lines.push_back({&file, pos});
                to.level = &netlist_.alters.back();
                continue;
            }
            if (to.deep > 0) continue;
            Level& level = to.current();
            switch (record.kind) {
            case RecordKind::Param: level.params.push_back({&file, &scope.params[i]}); break;
            case RecordKind::ParamFunction:
                level.functions.push_back({&file, &scope.param_functions[i]});
                break;
            case RecordKind::Model: level.models.push_back({&file, &scope.models[i]}); break;
            case RecordKind::Option: level.options.push_back({&file, &scope.options[i]}); break;
            case RecordKind::Analysis: analysis({&file, &scope, record}, depth, level); break;
            case RecordKind::Output:
            case RecordKind::Measure: level.run_lines.push_back({&file, &scope, record}); break;
            case RecordKind::Command: command({&file, &scope.commands[i]}, level); break;
            case RecordKind::Global: level.globals.push_back({&file, &scope.globals[i]}); break;
            case RecordKind::Connect: level.connects.push_back({&file, &scope.connects[i]}); break;
            case RecordKind::Data: level.data.push_back({&file, &scope.data[i]}); break;
            case RecordKind::InitialCondition:
                level.initial_conditions.push_back({&file, &scope.initial_conditions[i]});
                break;
            case RecordKind::Nodeset: level.nodesets.push_back({&file, &scope.nodesets[i]}); break;
            case RecordKind::Subckt:
                subckt(file, scope.subckts[i], level, depth + to.open.size());
                break;
            case RecordKind::Include:
                report_before(at, to, scope.includes[i].pos.start);
                if (const SourceFile* included = include(file, scope.includes[i], to)) {
                    return included;
                }
                break;
            case RecordKind::EncryptedBlock: netlist_.has_encrypted = true; break;
            case RecordKind::IgnoredEnd:
            case RecordKind::CondLine:
            case RecordKind::Alter:
                break;
            default: // an element line
                level.elements.push_back(ElementLine{&file, &scope, record});
                break;
            }
        }
        report_before(at, to, kEndOfText);
        return nullptr;
    }

    // Only the top level has analyses (decks `tran_in_body` and `temp_in_body`)
    void analysis(const RunLine& line, std::size_t depth, Level& level) {
        if (depth == 0) {
            level.analyses.push_back({line.file, &line.analysis()});
            level.run_lines.push_back(line);
            return;
        }
        const Span name = line.analysis().name;
        report(*line.file, messages::analysis_in_subckt(command_of(line.text(name))),
               Pos{name.start, name.line});
    }

    void command(const Item<Command>& command, Level& level) {
        const bool hdl = equals_ignore_case(command.text(command->name), "hdl");
        netlist_.has_hdl = netlist_.has_hdl || (hdl && netlist_.alters.empty());
        level.commands.push_back(command);
    }

    // A later definition of a name replaces the earlier one, in its place, and
    // keeps where the earlier ones are written (HSPICE rejects the deck:
    // `dup_subckt`).
    void subckt(const SourceFile& file, const Subckt& def, Level& level, std::size_t depth) {
        string_view name = text_of(file.text, def.name);
        Pos name_pos{def.name.start, def.name.line};
        if (depth >= kMaxNesting) {
            bool is_macro = starts_with_ignore_case(text_of(file.text, def.text), ".macro");
            string_view keyword = is_macro ? "macro" : "subckt";
            report(file, messages::nesting_too_deep(keyword, name, kMaxNesting), name_pos);
            return;
        }
        std::string key = subckt_key(name);
        auto known = level.subckt_index.find(key);
        std::size_t place = level.subckts.size();
        if (known == level.subckt_index.end()) {
            level.subckt_index.emplace(std::move(key), static_cast<std::uint32_t>(place));
            level.subckts.emplace_back();
        } else {
            place = known->second;
        }
        SubcktDef& subckt = level.subckts[place];
        if (subckt.def != nullptr) {
            Pos written{subckt.def->text.start, subckt.def->text.line};
            subckt.replaced.push_back(WrittenAt{subckt.file, written});
            const WrittenAt here{&file, Pos{def.text.start, def.text.line}};
            duplicate(DiagnosticKind::DuplicateSubckt, name, subckt.replaced.front(), here);
        }
        subckt.file = &file;
        subckt.def = &def;
        subckt.body = Level();

        Target body;
        body.level = &subckt.body;
        scope(file, def.body, body, depth + 1);
        close_all(body, name_pos, file);
        check_names(subckt.body);
    }

    // The definition of `name` at `here` comes after the one at `first`.
    void duplicate(DiagnosticKind kind, string_view name, const WrittenAt& first,
                   const WrittenAt& here) {
        const bool other_file = first.file != here.file;
        const bool read_twice = !other_file && first.pos.start == here.pos.start;
        report(*here.file,
               messages::duplicate_definition(kind, name, read_twice ? 0 : first.pos.line,
                                              other_file ? first.file->path : string_view()),
               here.pos);
    }

    // HSPICE rejects two cards of one name at one level (deck `inc_twice_params`),
    // and two `.data` blocks (deck `data_twice`). Not checked: those of an `.if`
    // branch and of an `.alter` run, which it was not asked about.
    void check_names(const Level& level) {
        check_names(level.models, DiagnosticKind::DuplicateModel);
        check_names(level.data, DiagnosticKind::DuplicateData);
    }
    template <class T>
    void check_names(const std::vector<Item<T>>& items, DiagnosticKind kind) {
        if (items.size() < 2) return;
        std::unordered_map<std::string, WrittenAt> first;
        first.reserve(items.size());
        for (const Item<T>& item : items) {
            const string_view name = item.text(item->name);
            const WrittenAt here{item.file, Pos{item->name.start, item->name.line}};
            const auto [known, is_first] = first.try_emplace(ascii_lower(name), here);
            if (!is_first) duplicate(kind, name, known->second, here);
        }
    }

    void cond_line(const SourceFile& file, const CondLine& line, Target& to, std::size_t depth) {
        string_view condition = text_of(file.text, line.condition);
        switch (line.kind) {
        case CondLine::Kind::If:
            if (to.deep > 0 || depth + to.open.size() >= kMaxNesting) {
                if (to.deep == 0) {
                    report(file, messages::nesting_too_deep("if", "(the block)", kMaxNesting),
                           line.pos);
                }
                to.deep += 1;
                return;
            }
            {
                // (its level gets no other block before it is closed)
                Level& level = to.current();
                level.blocks.push_back(IfBlock{place_after(level), {}, &file, line.pos});
                to.open.push_back(&level.blocks.back());
                to.open.back()->branches.push_back(IfBranch{true, condition, Level()});
            }
            return;
        case CondLine::Kind::EndIf:
            if (to.deep > 0) {
                to.deep -= 1;
            } else if (to.open.empty()) {
                report(file, messages::stray_cond("endif"), line.pos);
            } else {
                to.open.pop_back();
            }
            return;
        case CondLine::Kind::ElseIf:
        case CondLine::Kind::Else: {
            if (to.deep > 0) return; // a block that is not kept
            bool is_else = line.kind == CondLine::Kind::Else;
            string_view keyword = is_else ? "else" : "elseif";
            if (to.open.empty()) {
                report(file, messages::stray_cond(keyword), line.pos);
            } else if (!to.open.back()->branches.back().has_condition) {
                report(file, messages::after_else(keyword), line.pos);
            } else {
                to.open.back()->branches.push_back(
                    IfBranch{!is_else, is_else ? string_view() : condition, Level()});
            }
            return;
        }
        }
    }

    // Sets the parent of each definition of `level` and of the levels in it
    static void link_parents(Level& level, const SubcktDef* parent) {
        for (SubcktDef& def : level.subckts) {
            def.parent = parent;
            link_parents(def.body, &def);
        }
        for (IfBlock& block : level.blocks) {
            for (IfBranch& branch : block.branches) link_parents(branch.level, parent);
        }
    }

    static BlockPlace place_after(const Level& level) {
        BlockPlace at;
        at.params = level.params.size();
        at.functions = level.functions.size();
        at.models = level.models.size();
        at.elements = level.elements.size();
        at.options = level.options.size();
        at.analyses = level.analyses.size();
        at.run_lines = level.run_lines.size();
        at.commands = level.commands.size();
        at.connects = level.connects.size();
        at.initial_conditions = level.initial_conditions.size();
        at.nodesets = level.nodesets.size();
        at.data = level.data.size();
        return at;
    }

    // At the end of a level, or a line that cannot be in a block: an open
    // block is an error, and its statements so far stay in the netlist.
    void close_all(Target& to, Pos pos, const SourceFile& file) {
        if (!to.open.empty() || to.deep > 0) report(file, messages::missing_endif(), pos);
        to.deep = 0;
        to.open.clear();
    }

    // The file that an include line brings in, now the last of `reading_`; null
    // when it is not read, with the error
    const SourceFile* include(const SourceFile& file, const Include& line, Target& to) {
        const IncludeResult& result = deck_.includes[line.request];
        if (!result.ok()) {
            report(file, result.error);
            return nullptr;
        }
        const SourceFile& included = *deck_.files[result.file];
        if (past_room_) return nullptr; // (an earlier error said so)
        if (reading_.size() >= kMaxIncludeDepth) {
            report(file, messages::include_chain_too_long(kMaxIncludeDepth), line.pos);
            return nullptr;
        }
        if (included.text.size() > room_) {
            past_room_ = true;
            report(file, messages::includes_too_big(), line.pos);
            return nullptr;
        }
        room_ -= included.text.size();
        // The parser reads a file once, so only this walk sees a cycle.
        auto again = std::find(reading_.begin(), reading_.end(), result.file);
        if (again != reading_.end()) {
            std::string chain;
            for (auto it = again; it != reading_.end(); ++it) {
                chain += deck_.files[*it]->path + " -> ";
            }
            chain += included.path;
            report(file, messages::circular_include(chain), line.pos);
            return nullptr;
        }
        to.current().files.push_back(&included);
        reading_.push_back(result.file);
        return &included;
    }

    const Deck& deck_;
    Netlist& netlist_;
    // The files being read (indexes in Deck::files), the top file first.
    std::vector<std::uint32_t> reading_;
    // How much text the walk can still take in: files that each include the
    // next one twice expand to 2^n copies.
    std::size_t room_;
    bool past_room_ = false;
};

} // namespace

Netlist build_netlist(const Deck& deck) {
    Netlist netlist;
    Builder(deck, netlist).run(deck.top_files);
    return netlist;
}

Netlist build_netlist(const Deck& deck, std::size_t top) {
    Netlist netlist;
    Builder(deck, netlist).run({deck.top_files[top]});
    return netlist;
}

bool is_library(const Level& top) {
    bool library = true;
    for_each_branch(top, [&](const Level& level) { library = library && level.elements.empty(); });
    return library;
}

std::string subckt_key(std::string_view name) {
    return ascii_lower(name);
}

bool is_ground_name(std::string_view node) {
    // most names are none: their first character says so
    if (node.empty() || (node[0] != '0' && ascii_lower(node[0]) != 'g')) return false;
    for (std::string_view ground : kGroundNames) {
        if (equals_ignore_case(node, ground)) return true;
    }
    return false;
}

Span RunLine::name() const {
    if (kind() == RecordKind::Output) return output().name;
    return kind() == RecordKind::Measure ? measure().name : analysis().name;
}

const SubcktDef* Level::find_subckt(std::string_view name) const {
    return find_subckt_key(subckt_key(name));
}

const SubcktDef* Level::find_subckt_key(const std::string& key) const {
    if (subckts.empty()) return nullptr; // most levels define none
    auto found = subckt_index.find(key);
    return found == subckt_index.end() ? nullptr : &subckts[found->second];
}

const Passive& ElementLine::passive() const {
    switch (record.kind) {
    case RecordKind::Capacitor: return scope->capacitors[record.index];
    case RecordKind::Inductor: return scope->inductors[record.index];
    default: return scope->resistors[record.index];
    }
}

const Source& ElementLine::source() const {
    switch (record.kind) {
    case RecordKind::CurrentSource: return scope->current_sources[record.index];
    case RecordKind::Port: return scope->port_elements[record.index];
    default: return scope->voltage_sources[record.index];
    }
}

const ModelElement& ElementLine::model_element() const {
    switch (record.kind) {
    case RecordKind::Jfet: return scope->jfets[record.index];
    case RecordKind::Diode: return scope->diodes[record.index];
    default: return scope->bjts[record.index];
    }
}

Span ElementLine::name_span() const {
    switch (record.kind) {
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor: return passive().name;
    case RecordKind::VoltageSource:
    case RecordKind::CurrentSource:
    case RecordKind::Port: return source().name;
    case RecordKind::Mosfet: return mosfet().name;
    case RecordKind::Bjt:
    case RecordKind::Jfet:
    case RecordKind::Diode: return model_element().name;
    case RecordKind::SubcktCall: return subckt_call().name;
    case RecordKind::ControlledSource: return controlled_source().name;
    case RecordKind::MutualInductor: return mutual_inductor().name;
    default: return other_element().name;
    }
}

} // namespace spice
