// Builds the netlist of a deck: the walk of its files, `.subckt` bodies,
// `.if` blocks and `.alter` runs.
//
// A file or body is read in segments, split at each include, `.if` or
// `.alter` line. A segment that is not in the netlist (in a block nested too
// deep, after an `.alter` line that an include brings into a `.subckt` body)
// reports no diagnostics.
#include <algorithm>
#include <limits>
#include <utility>

#include "deck/include_limits.h"
#include "messages.h"
#include "parse/body.h"
#include "spice/netlist.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

constexpr std::size_t kEndOfText = std::numeric_limits<std::size_t>::max(); // of any file

// Where the statements go: a level, or the last branch of its innermost
// open `.if` block. A block can open in one file and close in another, so a
// Target goes through the includes. Each `.subckt` body has its own.
struct Target {
    Level* level = nullptr;
    std::vector<IfBlock> open; // the open blocks, the outermost first
    std::size_t deep = 0;      // the open blocks that are nested too deep: not kept

    Level& current() { return open.empty() ? *level : open.back().branches.back().level; }
};

std::size_t total_text(const Deck& deck) {
    std::size_t total = 0;
    for (const auto& file : deck.files) total += file->text.size();
    return total;
}

class Builder {
  public:
    Builder(const Deck& deck, Netlist& netlist)
        : deck_(deck), netlist_(netlist), limits_(total_text(deck)) {}

    // The top files `tops` (indexes in Deck::files), in order
    void run(const std::vector<std::uint32_t>& tops) {
        Target to;
        to.level = &netlist_.top;
        const SourceFile* last = nullptr;
        for (std::uint32_t top : tops) {
            const SourceFile& file = *deck_.files[top];
            reading_.push_back(top);
            to.current().files.push_back(&file);
            scope(file, file.root, to, 0);
            reading_.pop_back();
            last = &file;
        }
        if (last != nullptr) {
            // The error is at the `.end` line.
            Pos end;
            if (last->has_after_end) end = Pos{last->after_end.start, last->after_end.line};
            close_all(to, end, *last);
        }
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
        if (!diagnostic.is_warning()) netlist_.has_errors = true;
        netlist_.diagnostics.push_back(NetlistDiagnostic{&file, diagnostic});
    }

    // Adds the statements of `scope` (a file or a `.subckt` body) to `to`.
    // `depth`: the `.subckt` bodies around it, across includes.
    void scope(const SourceFile& file, const Scope& scope, Target& to, std::size_t depth) {
        // By place: each segment reports its own.
        std::vector<const Diagnostic*> diagnostics;
        diagnostics.reserve(scope.diagnostics.size());
        for (const Diagnostic& d : scope.diagnostics) diagnostics.push_back(&d);
        std::stable_sort(diagnostics.begin(), diagnostics.end(),
                         [](const Diagnostic* a, const Diagnostic* b) {
                             return a->pos.start < b->pos.start;
                         });
        std::size_t next_diagnostic = 0;
        std::size_t begin = 0; // the first record of the segment
        // After an `.alter` line that an include brings into a `.subckt` body:
        // the rest of the file is not read
        bool after_alter = false;

        // `end` is the record of the line that starts at `line_start`.
        auto end_segment = [&](std::size_t end, std::size_t line_start) {
            bool kept = !after_alter && to.deep == 0;
            if (kept) segment(file, scope, begin, end, to, depth);
            for (; next_diagnostic < diagnostics.size(); ++next_diagnostic) {
                const Diagnostic& d = *diagnostics[next_diagnostic];
                if (d.pos.start >= line_start) break;
                if (kept) report(file, d);
            }
            begin = end + 1;
        };

        for (std::size_t k = 0; k < scope.order.size(); ++k) {
            Record record = scope.order[k];
            switch (record.kind) {
            case RecordKind::Include: {
                const Include& line = scope.includes[record.index];
                end_segment(k, line.pos.start);
                if (!after_alter && to.deep == 0) include(file, line, to, depth);
                break;
            }
            case RecordKind::CondLine: {
                const CondLine& line = scope.cond_lines[record.index];
                end_segment(k, line.pos.start);
                if (!after_alter) cond_line(file, line, to, depth);
                break;
            }
            case RecordKind::Alter: {
                Pos pos = scope.alters[record.index].pos;
                end_segment(k, pos.start);
                // HSPICE stops at an `.alter` line in an `.if` block.
                close_all(to, pos, file);
                if (depth == 0) {
                    // The statements after it, up to the next one, are its run.
                    netlist_.alters.emplace_back();
                    netlist_.alter_lines.push_back({&file, pos});
                    to.level = &netlist_.alters.back();
                } else {
                    report(file, messages::alter_in_included_subckt(), pos);
                    after_alter = true;
                }
                break;
            }
            default:
                break; // a record of the segment
            }
        }
        end_segment(scope.order.size(), kEndOfText);
    }

    void segment(const SourceFile& file, const Scope& scope, std::size_t begin, std::size_t end,
                 Target& to, std::size_t depth) {
        Level& level = to.current();
        for (std::size_t k = begin; k < end; ++k) {
            Record record = scope.order[k];
            std::uint32_t i = record.index;
            switch (record.kind) {
            case RecordKind::Param: level.params.push_back({&file, &scope.params[i]}); break;
            case RecordKind::ParamFunction:
                level.functions.push_back({&file, &scope.param_functions[i]});
                break;
            case RecordKind::Model: level.models.push_back({&file, &scope.models[i]}); break;
            case RecordKind::Option: level.options.push_back({&file, &scope.options[i]}); break;
            case RecordKind::Command: level.commands.push_back({&file, &scope.commands[i]}); break;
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
            case RecordKind::ProtectedRegion:
            case RecordKind::IgnoredEnd:
            case RecordKind::Include:
            case RecordKind::CondLine:
            case RecordKind::Alter:
                break;
            default: // an element line
                level.elements.push_back(ElementLine{&file, &scope, record});
                break;
            }
        }
    }

    // A later definition of a name replaces the earlier one, in its place,
    // and keeps where the earlier ones are written (HSPICE rejects the deck:
    // golden `dup_subckt`).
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
            const WrittenAt& first = subckt.replaced.front();
            string_view other_file;
            if (first.file != &file) other_file = first.file->path;
            report(file, messages::duplicate_subckt(name, first.pos.line, other_file), name_pos);
        }
        subckt.file = &file;
        subckt.def = &def;
        subckt.body = Level();

        Target body;
        body.level = &subckt.body;
        scope(file, def.body, body, depth + 1);
        close_all(body, name_pos, file);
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
                IfBlock block;
                block.at = place_after(to.current());
                block.file = &file;
                block.pos = line.pos;
                block.branches.push_back(IfBranch{true, condition, Level()});
                to.open.push_back(std::move(block));
            }
            return;
        case CondLine::Kind::EndIf:
            if (to.deep > 0) {
                to.deep -= 1;
            } else if (to.open.empty()) {
                report(file, messages::stray_cond("endif"), line.pos);
            } else {
                close_block(to);
            }
            return;
        case CondLine::Kind::ElseIf:
        case CondLine::Kind::Else: {
            if (to.deep > 0) return; // a block that is not kept
            bool is_else = line.kind == CondLine::Kind::Else;
            string_view keyword = is_else ? "else" : "elseif";
            if (to.open.empty()) {
                report(file, messages::stray_cond(keyword), line.pos);
            } else if (!to.open.back().branches.back().has_condition) {
                report(file, messages::after_else(keyword), line.pos);
            } else {
                to.open.back().branches.push_back(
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
        at.commands = level.commands.size();
        at.connects = level.connects.size();
        return at;
    }

    // The innermost open block goes to the level around it.
    static void close_block(Target& to) {
        IfBlock block = std::move(to.open.back());
        to.open.pop_back();
        to.current().blocks.push_back(std::move(block));
    }

    // At the end of a level, or a line that cannot be in a block: an open
    // block is an error, and its statements so far stay in the netlist.
    void close_all(Target& to, Pos pos, const SourceFile& file) {
        if (!to.open.empty() || to.deep > 0) report(file, messages::missing_endif(), pos);
        to.deep = 0;
        while (!to.open.empty()) close_block(to);
    }

    void include(const SourceFile& file, const Include& line, Target& to, std::size_t depth) {
        const IncludeResult& result = deck_.includes[line.request];
        if (!result.ok()) {
            report(file, result.error);
            return;
        }
        const SourceFile& included = *deck_.files[result.file];
        Diagnostic past_limit;
        switch (limits_.step(reading_.size(), included.text.size(), past_limit)) {
        case IncludeLimits::Step::Follow: break;
        case IncludeLimits::Step::Skip: report(file, past_limit, line.pos); return;
        case IncludeLimits::Step::SkipQuietly: return;
        }
        // The parser reads a file once, so only this walk sees a cycle.
        auto again = std::find(reading_.begin(), reading_.end(), result.file);
        if (again != reading_.end()) {
            std::string chain;
            for (auto it = again; it != reading_.end(); ++it) {
                chain += deck_.files[*it]->path + " -> ";
            }
            chain += included.path;
            report(file, messages::circular_include(chain), line.pos);
            return;
        }
        to.current().files.push_back(&included);
        reading_.push_back(result.file);
        scope(included, included.root, to, depth);
        reading_.pop_back();
    }

    const Deck& deck_;
    Netlist& netlist_;
    // The files being read (indexes in Deck::files), the top file first.
    std::vector<std::uint32_t> reading_;
    IncludeLimits limits_;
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
    if (record.kind == RecordKind::CurrentSource) return scope->current_sources[record.index];
    return scope->voltage_sources[record.index];
}

Span ElementLine::name_span() const {
    switch (record.kind) {
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor: return passive().name;
    case RecordKind::VoltageSource:
    case RecordKind::CurrentSource: return source().name;
    case RecordKind::Mosfet: return mosfet().name;
    case RecordKind::Bjt: return bjt().name;
    case RecordKind::Diode: return diode().name;
    case RecordKind::SubcktCall: return subckt_call().name;
    case RecordKind::ControlledSource: return controlled_source().name;
    case RecordKind::MutualInductor: return mutual_inductor().name;
    default: return other_element().name;
    }
}

} // namespace spice
