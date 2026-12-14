// Builds the netlist of a deck: the walk of its files, `.subckt` bodies
// and `.if` blocks.
//
// A file (or a `.subckt` body) is read in segments: the records between
// two lines that change where statements go (an include, an `.if` line, an
// `.alter` line). The diagnostics of a segment are reported after its
// records, so that the diagnostics of a part that is not in the netlist
// (after `.alter`, in a block that is nested too deep) are left out.
#include <algorithm>
#include <limits>
#include <utility>

#include "messages.h"
#include "parse/body.h"
#include "spice/netlist.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// How much text the includes can expand to, past 16 copies of every file
constexpr std::size_t kIncludeRoom = std::size_t{1} << 30;

// A place after the text of any file
constexpr std::size_t kEndOfText = std::numeric_limits<std::size_t>::max();

// Where the statements go: a level, or the last branch of the innermost
// open `.if` block of that level. A block can open in one file and close in
// another, so a Target goes through the includes. Each `.subckt` body has
// its own.
struct Target {
    Level* level = nullptr;
    std::vector<IfBlock> open; // the open blocks, the outermost first
    std::size_t deep = 0;      // the open blocks that are nested too deep: not kept

    Level& current() { return open.empty() ? *level : open.back().branches.back().level; }
};

class Builder {
  public:
    Builder(const Deck& deck, Netlist& netlist) : deck_(deck), netlist_(netlist) {
        std::size_t total = 0;
        for (const auto& file : deck.files) total += file->text.size();
        room_ = total * 16 + kIncludeRoom;
    }

    void run() {
        Target to;
        to.level = &netlist_.top;
        const SourceFile* last = nullptr;
        for (std::uint32_t top : deck_.top_files) {
            const SourceFile& file = *deck_.files[top];
            reading_.push_back(top);
            scope(file, file.root, to, 0);
            reading_.pop_back();
            last = &file;
        }
        if (last != nullptr) {
            // (the error is at the `.end` line)
            Pos end;
            if (last->has_after_end) end = Pos{last->after_end.start, last->after_end.line};
            close_all(to, end, *last);
        }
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

    // Adds the statements of `scope` (a file, or a `.subckt` body) of
    // `file` to `to`. `depth`: how many `.subckt` bodies are around it,
    // counted across the include lines.
    void scope(const SourceFile& file, const Scope& scope, Target& to, std::size_t depth) {
        // The diagnostics of the scope, by place: each segment takes its own.
        std::vector<const Diagnostic*> diagnostics;
        diagnostics.reserve(scope.diagnostics.size());
        for (const Diagnostic& d : scope.diagnostics) diagnostics.push_back(&d);
        std::stable_sort(diagnostics.begin(), diagnostics.end(),
                         [](const Diagnostic* a, const Diagnostic* b) {
                             return a->pos.start < b->pos.start;
                         });
        std::size_t next_diagnostic = 0;
        std::size_t begin = 0;    // the first record of the segment
        bool after_alter = false; // the netlist of a file ends at its first `.alter` line

        // Ends the segment at the record `end`, a line at the place
        // `line_start` of the text: adds the records of the segment and
        // reports its diagnostics, unless this part is not in the netlist.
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
                // (HSPICE stops at an `.alter` line in an `.if` block)
                close_all(to, pos, file);
                to.current().alter_runs += 1;
                after_alter = true;
                break;
            }
            default:
                break; // (a record of the segment)
            }
        }
        end_segment(scope.order.size(), kEndOfText);
    }

    // Adds the records `begin..end` of `scope` to the level that takes
    // statements now.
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

    // Adds the definition `def` to `level`, with its body. A later
    // definition of a name replaces an earlier one, at the place of the
    // earlier one.
    void subckt(const SourceFile& file, const Subckt& def, Level& level, std::size_t depth) {
        string_view name = text_of(file.text, def.name);
        Pos name_pos{def.name.start, def.name.line};
        if (depth >= kMaxNesting) {
            string_view keyword =
                starts_with_ignore_case(text_of(file.text, def.text), ".macro") ? "macro" : "subckt";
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
            report(file, messages::duplicate_subckt(name), name_pos);
            place = known->second;
        }
        SubcktDef& subckt = level.subckts[place];
        subckt.file = &file;
        subckt.def = &def;
        subckt.body = Level();

        Target body;
        body.level = &subckt.body;
        scope(file, def.body, body, depth + 1);
        close_all(body, name_pos, file);
    }

    // Reads an `.if`, `.elseif`, `.else` or `.endif` line.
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
            if (to.deep > 0) return; // (a line of a block that is not kept)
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

    static BlockPlace place_after(const Level& level) {
        BlockPlace at;
        at.params = level.params.size();
        at.functions = level.functions.size();
        at.models = level.models.size();
        at.elements = level.elements.size();
        at.options = level.options.size();
        at.commands = level.commands.size();
        return at;
    }

    // Ends the innermost open block: it goes to the level around it.
    static void close_block(Target& to) {
        IfBlock block = std::move(to.open.back());
        to.open.pop_back();
        to.current().blocks.push_back(std::move(block));
    }

    // The end of a level (or a line that cannot be in a block, at `pos`):
    // the blocks that are still open are an error, and their statements
    // stay in the netlist as the blocks are read so far.
    void close_all(Target& to, Pos pos, const SourceFile& file) {
        if (!to.open.empty() || to.deep > 0) report(file, messages::missing_endif(), pos);
        to.deep = 0;
        while (!to.open.empty()) close_block(to);
    }

    // Follows the include line `line` of `file`: the statements of the
    // file that it names go to `to`.
    void include(const SourceFile& file, const Include& line, Target& to, std::size_t depth) {
        const IncludeResult& result = deck_.includes[line.request];
        if (!result.ok()) {
            report(file, result.error);
            return;
        }
        if (past_room_) return; // (an earlier error said why)
        if (reading_.size() >= kMaxIncludeDepth) {
            report(file, messages::include_chain_too_long(kMaxIncludeDepth), line.pos);
            return;
        }
        const SourceFile& included = *deck_.files[result.file];
        if (included.text.size() > room_) {
            past_room_ = true;
            report(file, messages::includes_too_big(), line.pos);
            return;
        }
        room_ -= included.text.size();
        // The parser reads a file once, so it does not see a cycle: this
        // walk does, and does not follow it.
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
        reading_.push_back(result.file);
        scope(included, included.root, to, depth);
        reading_.pop_back();
    }

    const Deck& deck_;
    Netlist& netlist_;
    // The files being read (indexes in Deck::files), the top file first:
    // an include of one of them is an include cycle.
    std::vector<std::uint32_t> reading_;
    std::size_t room_ = 0;   // how much text the includes can still take in
    bool past_room_ = false; // the includes took in too much text
};

} // namespace

Netlist build_netlist(const Deck& deck) {
    Netlist netlist;
    Builder(deck, netlist).run();
    return netlist;
}

std::string subckt_key(std::string_view name) {
    return ascii_lower(name);
}

const SubcktDef* Level::find_subckt(std::string_view name) const {
    auto found = subckt_index.find(subckt_key(name));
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

std::string_view ElementLine::name() const {
    switch (record.kind) {
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor: return text(passive().name);
    case RecordKind::VoltageSource:
    case RecordKind::CurrentSource: return text(source().name);
    case RecordKind::Mosfet: return text(mosfet().name);
    case RecordKind::Bjt: return text(bjt().name);
    case RecordKind::Diode: return text(diode().name);
    case RecordKind::SubcktCall: return text(subckt_call().name);
    case RecordKind::ControlledSource: return text(controlled_source().name);
    case RecordKind::MutualInductor: return text(mutual_inductor().name);
    default: return text(other_element().name);
    }
}

} // namespace spice
