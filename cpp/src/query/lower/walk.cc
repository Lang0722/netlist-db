#include <algorithm>

#include "parse/body.h"
#include "query/defs.h"
#include "query/lower/lowering.h"
#include "query/show.h"
#include "scan/number.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

// The names that the lowering adds itself, not from the deck: the value
// of R, C, L, the parts of a V or I source, `temp`, the names of the
// numbers after a model name and the types of models. The first spelling
// of one of them in the deck is the spelling that answers show.
const std::initializer_list<string_view> kBuiltinNames = {
    "r",    "c",  "l",    "dc", "ac",  "acphase", "temp", "tc1",  "tc2", "l",   "w",  "ad",
    "as",   "pd", "ps",   "nrd", "nrs", "area",    "pj",   "area", "amp", "c",   "core", "d",
    "l",    "njf", "nmos", "npn", "opt", "pjf",     "pmos", "pnp",  "r",   "u",   "w",  "s"};

std::size_t total_text(const Deck& deck) {
    std::size_t total = 0;
    for (const auto& file : deck.files) total += file->text.size();
    return total;
}

// An include line, an `.if` line or an `.alter` line: the statements
// before it and after it are read as two runs.
bool splits_statements(RecordKind kind) {
    return kind == RecordKind::Include || kind == RecordKind::CondLine ||
           kind == RecordKind::Alter;
}

// The line of a record: that of its name.
std::uint32_t line_of(const Scope& scope, Record record) {
    std::size_t i = record.index;
    switch (record.kind) {
    case RecordKind::Resistor: return scope.resistors[i].name.line;
    case RecordKind::Capacitor: return scope.capacitors[i].name.line;
    case RecordKind::Inductor: return scope.inductors[i].name.line;
    case RecordKind::VoltageSource: return scope.voltage_sources[i].name.line;
    case RecordKind::CurrentSource: return scope.current_sources[i].name.line;
    case RecordKind::Mosfet: return scope.mosfets[i].name.line;
    case RecordKind::Bjt: return scope.bjts[i].name.line;
    case RecordKind::Diode: return scope.diodes[i].name.line;
    case RecordKind::SubcktCall: return scope.subckt_calls[i].name.line;
    case RecordKind::ControlledSource: return scope.controlled_sources[i].name.line;
    case RecordKind::MutualInductor: return scope.mutual_inductors[i].name.line;
    case RecordKind::OtherElement: return scope.other_elements[i].name.line;
    case RecordKind::Param: return scope.params[i].key.line;
    case RecordKind::ParamFunction: return scope.param_functions[i].name.line;
    case RecordKind::Global: return scope.globals[i].line;
    case RecordKind::Connect: return scope.connects[i].node1.line;
    case RecordKind::Option: return scope.options[i].name.line;
    case RecordKind::Model: return scope.models[i].name.line;
    case RecordKind::Data: return scope.data[i].name.line;
    case RecordKind::InitialCondition: return scope.initial_conditions[i].node.line;
    case RecordKind::Nodeset: return scope.nodesets[i].node.line;
    case RecordKind::Command: return scope.commands[i].name.line;
    case RecordKind::ProtectedRegion: return scope.protected_regions[i].first_line;
    case RecordKind::IgnoredEnd: return scope.ignored_ends[i];
    case RecordKind::Include: return scope.includes[i].pos.line;
    case RecordKind::CondLine: return scope.cond_lines[i].pos.line;
    case RecordKind::Alter: return scope.alters[i].pos.line;
    case RecordKind::Subckt: return scope.subckts[i].name.line;
    }
    return 0;
}

// The order of the records of one line (the items of one `.param` line
// are parameters and functions): the notes of the line first, then by
// kind.
int rank_on_line(RecordKind kind) {
    switch (kind) {
    case RecordKind::ProtectedRegion:
    case RecordKind::IgnoredEnd:
        return 0;
    case RecordKind::Subckt: return 1;
    case RecordKind::Model: return 3;
    case RecordKind::Param: return 4;
    case RecordKind::ParamFunction: return 5;
    case RecordKind::Global: return 6;
    case RecordKind::Connect: return 7;
    case RecordKind::Option: return 8;
    case RecordKind::Command: return 9;
    default: return 2; // an element line
    }
}

// Frees the spare room of `list`, unless the list is large. Freeing it
// copies the list. The spare room of a large list is memory that was
// never written, which costs nothing, and its copy would need as much
// memory again next to it, at the moment when the load holds the most.
template <class T>
void free_spare_room(std::vector<T>& list) {
    constexpr std::size_t kLargeList = std::size_t{1} << 20; // bytes
    if (list.capacity() * sizeof(T) < kLargeList) list.shrink_to_fit();
}

// Frees the spare room of the lists of `def`, once its body is lowered.
void free_spare_room(Def& def) {
    free_spare_room(def.elements);
    free_spare_room(def.pins);
    free_spare_room(def.element_params);
    free_spare_room(def.params);
    free_spare_room(def.card_params);
}

// The first word of `line`, up to its first white space
string_view first_word(string_view line) {
    std::size_t end = 0;
    while (end < line.size()) {
        Char c = first_char(line.substr(end));
        if (is_whitespace(c.code)) break;
        end += c.len;
    }
    return line.substr(0, end);
}

} // namespace

// --------------------------------------------------------------- the run

Lowering::Lowering(Deck& deck, Database& db)
    : deck_(deck),
      db_(db),
      visited_(deck.files.size(), false),
      limits_(total_text(deck)),
      file_defs_(deck.files.size()) {
    std::size_t text_size = total_text(deck);
    db_.files.reserve(deck.files.size());
    for (auto& file : deck.files) db_.files.push_back(File{file->path, std::move(file->text), {}});
    db_.names = Interner(kBuiltinNames);
    // An estimate of one new name for each 48 bytes of text. It only sizes
    // the table of names at the start: a low estimate costs a regrowth,
    // and a high one costs memory that is not used.
    db_.names.reserve(text_size / 48);
    mos_ = read_mos_prepass(deck_, db_.files);
}

bool Lowering::run(const LoadOptions& options, LoadError& error) {
    std::uint32_t top = deck_.top_files[0];
    start_root(top);
    visited_[top] = true;
    reading_.push_back(top);
    file_defs_[top].push_back(kRoot);
    non_utf8(top);
    scope(deck_.files[top]->root, Place{top, kRoot, 0, true});
    reading_.pop_back();
    free_spare_room(db_.def(kRoot));
    report_after_end(top);
    write_analysis_counts();
    db_.swept = swept_names();
    report_unused_overrides(options);
    if (!choose_root(options, error)) return false;

    BinOptions defaults;
    double* numbers[] = {&db_.bin_options.scale, &db_.bin_options.scalm, &db_.bin_options.defl,
                         &db_.bin_options.defw};
    const double fallback[] = {defaults.scale, defaults.scalm, defaults.defl, defaults.defw};
    for (std::size_t k = 0; k < 4; ++k) {
        // a last number of 0 or less gives the default back
        bool set = bins_.has_number[k] && bins_.number[k] > 0.0;
        *numbers[k] = set ? bins_.number[k] : fallback[k];
    }
    db_.bin_options.wnflag = bins_.has_wnflag ? bins_.wnflag : defaults.wnflag;
    std::sort(db_.skipped.begin(), db_.skipped.end());
    db_.skipped.erase(std::unique(db_.skipped.begin(), db_.skipped.end()), db_.skipped.end());
    return true;
}

// Adds the root (the top level of the top file), and the note of the
// title line when the parser read line 1 by `TitleLine::Auto`.
void Lowering::start_root(std::uint32_t top) {
    Def root;
    root.name = db_.names.intern("");
    root.loc = loc(top, 1);
    root.text.file = top;
    db_.defs.push_back(std::move(root));
    def_sites_.push_back(site_);
    const SourceFile& file = *deck_.files[top];
    if (file.has_title_info) {
        string_view line = text_of(db_.files[top].text, file.title_info.line);
        report(Level::Info, "title_line",
               file.title_info.message + ". Line: `" + shorten(trim_end(trim_start(line))) + "`",
               loc(top, 1));
    }
}

// Notes the lines after the `.end` line of the top file, which are not
// read.
void Lowering::report_after_end(std::uint32_t top) {
    const SourceFile& file = *deck_.files[top];
    if (!file.has_after_end || file.after_end.lines == 0) return;
    bool one = file.after_end.lines == 1;
    string message = std::to_string(file.after_end.lines);
    message += one ? " line after `.end` was not read: it does"
                   : " lines after `.end` were not read: they do";
    message += " not join this deck, as in HSPICE. A second deck after `.end` (HSPICE runs it "
               "as a second job) is not loaded";
    report(Level::Info, "after_end", std::move(message), loc(top, file.after_end.line));
}

// Warns about each `.lib` override that matched no `.lib` call.
void Lowering::report_unused_overrides(const LoadOptions& options) {
    for (std::size_t k = 0; k < options.lib_overrides.size(); ++k) {
        if (k < deck_.lib_override_matched.size() && deck_.lib_override_matched[k]) continue;
        const LibOverride& o = options.lib_overrides[k];
        report(Level::Warning, "lib_override_unused",
               "the override of section `" + o.from + "` of \"" + o.file + "\" (to `" + o.to +
                   "`) matched no `.lib` call: it changed nothing");
    }
}

// The root of the instance paths: `options.top`, else the top level when
// it has element lines of the first run.
bool Lowering::choose_root(const LoadOptions& options, LoadError& error) {
    if (!options.has_top) {
        const std::vector<Element>& elements = db_.def(kRoot).elements;
        bool has_lines = std::any_of(elements.begin(), elements.end(),
                                     [](const Element& e) { return e.alter == 0; });
        db_.root.kind = has_lines ? Root::Kind::TopLevel : Root::Kind::None;
        return true;
    }
    DefLookup found = find_def(db_, options.top);
    switch (found.kind) {
    case DefLookup::Kind::Found:
        db_.root.kind = Root::Kind::Subckt;
        db_.root.subckt = found.def;
        return true;
    case DefLookup::Kind::NotFound:
        error.message = "no subckt named `" + options.top + "` (from `top`)";
        break;
    case DefLookup::Kind::Ambiguous:
        error.message = "`" + options.top + "` names " + std::to_string(found.names.size()) +
                        " nested definitions (" + join(found.names, ", ") +
                        "): pass the qualified name";
        break;
    }
    error.kind = LoadError::Kind::NoTopLevel;
    return false;
}

// -------------------------------------------------------------- the walk

// Lowers the statements of `scope` (a file, or a `.subckt` body).
//
// The statements between two lines that split them (an include line, an
// `.if` line, an `.alter` line) are one run, lowered by `statements` with
// the diagnostics of their lines.
void Lowering::scope(const Scope& scope, const Place& at) {
    const std::vector<Record>& order = scope.order;
    const std::vector<Diagnostic>& diagnostics = scope.diagnostics;
    std::size_t first = 0;
    std::size_t first_diagnostic = 0;
    for (;;) {
        std::size_t last = first;
        while (last < order.size() && !splits_statements(order[last].kind)) ++last;
        std::size_t last_diagnostic = diagnostics.size();
        if (last < order.size()) {
            std::uint32_t split_line = line_of(scope, order[last]);
            last_diagnostic = first_diagnostic;
            while (last_diagnostic < diagnostics.size() &&
                   diagnostics[last_diagnostic].pos.line < split_line) {
                ++last_diagnostic;
            }
        }
        statements(scope, first, last, first_diagnostic, last_diagnostic, at);
        if (last == order.size()) return;

        Record split = order[last];
        if (split.kind == RecordKind::Include) {
            include(scope.includes[split.index], at);
        } else if (split.kind == RecordKind::CondLine) {
            cond_line(scope.cond_lines[split.index], at);
        } else if (at.def != kRoot) {
            // reached through an `.include` in a `.subckt` body (the parser
            // rejects `.alter` in the body itself)
            alter_in_subckt(scope.alters[split.index], at);
        } else {
            alter_block(scope.alters[split.index], at);
        }
        first = last + 1;
        first_diagnostic = last_diagnostic;
    }
}

// Lowers the records [first, last) of `scope`, which no line splits, and
// reports its diagnostics [first_diagnostic, last_diagnostic), all in the
// order of the lines: the diagnostic of a line comes before its
// statement, so the diagnostics of a file are in line order, and a name
// gets the spelling of its first line.
void Lowering::statements(const Scope& scope, std::size_t first, std::size_t last,
                          std::size_t first_diagnostic, std::size_t last_diagnostic,
                          const Place& at) {
    if (alter_ == 0) {
        data_blocks(scope, first, last, at);
        skipped_elements(scope, first_diagnostic, last_diagnostic, at);
    }
    const std::vector<Record>& order = scope.order;
    std::size_t diagnostic = first_diagnostic;
    auto report_up_to = [&](std::uint32_t line) {
        for (; diagnostic < last_diagnostic; ++diagnostic) {
            const Diagnostic& d = scope.diagnostics[diagnostic];
            if (d.pos.line > line) break;
            if (at.report) parser_diagnostic(d, at);
        }
    };
    std::vector<Record> same_line;
    std::size_t i = first;
    while (i < last) {
        std::uint32_t line = line_of(scope, order[i]);
        std::size_t next = i + 1;
        while (next < last && line_of(scope, order[next]) == line) ++next;
        report_up_to(line);
        if (next == i + 1) {
            statement(scope, order[i], at);
        } else {
            same_line.assign(order.begin() + static_cast<std::ptrdiff_t>(i),
                             order.begin() + static_cast<std::ptrdiff_t>(next));
            std::stable_sort(same_line.begin(), same_line.end(), [](Record a, Record b) {
                return rank_on_line(a.kind) < rank_on_line(b.kind);
            });
            for (Record record : same_line) statement(scope, record, at);
        }
        i = next;
    }
    report_up_to(UINT32_MAX);
}

void Lowering::statement(const Scope& scope, Record record, const Place& at) {
    std::size_t i = record.index;
    switch (record.kind) {
    case RecordKind::Resistor: return element(scope.resistors[i], ElemKind::Resistor, "r", at);
    case RecordKind::Capacitor: return element(scope.capacitors[i], ElemKind::Capacitor, "c", at);
    case RecordKind::Inductor: return element(scope.inductors[i], ElemKind::Inductor, "l", at);
    case RecordKind::VoltageSource: return element(scope.voltage_sources[i], ElemKind::Vsource, at);
    case RecordKind::CurrentSource: return element(scope.current_sources[i], ElemKind::Isource, at);
    case RecordKind::Mosfet: return element(scope.mosfets[i], at);
    case RecordKind::Bjt: return element(scope.bjts[i], at);
    case RecordKind::Diode: return element(scope.diodes[i], at);
    case RecordKind::SubcktCall: return element(scope.subckt_calls[i], at);
    case RecordKind::ControlledSource: return element(scope.controlled_sources[i], at);
    case RecordKind::MutualInductor: return element(scope.mutual_inductors[i], at);
    case RecordKind::OtherElement: return element(scope.other_elements[i], at);
    case RecordKind::Param: return param(scope.params[i], at);
    case RecordKind::ParamFunction: return function(scope.param_functions[i], at);
    case RecordKind::Global: return global(scope.globals[i], at);
    case RecordKind::Connect: return connect(scope.connects[i], at);
    case RecordKind::Option: return option(scope.options[i], at);
    case RecordKind::Model: return model(scope.models[i], at);
    case RecordKind::Command: return command(scope.commands[i], at);
    case RecordKind::Subckt: return subckt(scope.subckts[i], at);
    case RecordKind::ProtectedRegion:
        if (at.report) protected_region(scope.protected_regions[i], at);
        return;
    case RecordKind::IgnoredEnd:
        if (at.report) end_in_include(scope.ignored_ends[i], at);
        return;
    // `.data` blocks are read before the run (`data_blocks`); the queries
    // do not read `.ic` and `.nodeset`.
    case RecordKind::Data:
    case RecordKind::InitialCondition:
    case RecordKind::Nodeset:
    // (these split the statements: `scope` reads them)
    case RecordKind::Include:
    case RecordKind::CondLine:
    case RecordKind::Alter:
        return;
    }
}

// Keeps the element lines that an error skipped (a line that starts with
// a letter): their pins are not known.
void Lowering::skipped_elements(const Scope& scope, std::size_t first, std::size_t last,
                                const Place& at) {
    LineMemo lines;
    for (std::size_t k = first; k < last; ++k) {
        const Diagnostic& d = scope.diagnostics[k];
        if (!d.pos.is_set()) continue;
        string_view line = lines.line_at(at.file, text(at), d.pos.start);
        if (line.empty() || !is_ascii_letter(line.front())) continue;
        db_.skipped.push_back(SkippedLine{at.def, ascii_lower(first_word(line))});
    }
}

// Warns, at its first bad line, that `file` has bytes that are not UTF-8.
// One warning for a file: a file read for two `.lib` sections gives one,
// for the first section with such bytes.
void Lowering::non_utf8(std::uint32_t file) {
    std::uint32_t line = deck_.files[file]->non_utf8_line;
    const string& path = db_.files[file].path;
    if (line == 0 || !warned_non_utf8_.insert(path).second) return;
    report(Level::Warning, "non_utf8",
           "\"" + path +
               "\" has bytes that are not UTF-8 (the first that was read is on this line): each "
               "one was read as a private character, one for each byte value, and the "
               "statements were kept",
           loc(file, line));
}

// Starts an `.alter` block: the statements after its line belong to it.
void Lowering::alter_block(const Alter& line, const Place& at) {
    LocIdx place = loc(at, line.pos.line);
    db_.alters.push_back(place);
    alter_ = static_cast<std::uint32_t>(db_.alters.size());
    report(Level::Info, "alter_block",
           ".alter #" + std::to_string(alter_) +
               ": answers describe the first run only; the statements of this block (up to the "
               "next `.alter`) are not applied",
           place);
}

// Reports an `.alter` line that an `.include` brings into the body of a
// definition, once for a line. The line is ignored: the statements after
// it stay in the run they are in.
void Lowering::alter_in_subckt(const Alter& line, const Place& at) {
    LocIdx place = loc(at, line.pos.line);
    if (std::find(alter_errors_.begin(), alter_errors_.end(), place) != alter_errors_.end()) {
        return;
    }
    alter_errors_.push_back(place);
    report(Level::Error, "alter_in_subckt",
           "`.alter` inside the body of subckt `" + def_name(db_, at.def) +
               "` (through an `.include`): `.alter` belongs at the top level of the deck. The "
               "`.alter` line was ignored, so the statements after it stay in the first run",
           place);
}

// The queries do not evaluate `.if` blocks: they read all the branches.
// One warning for each block says so.
void Lowering::cond_line(const CondLine& line, const Place& at) {
    switch (line.kind) {
    case CondLine::Kind::If:
        ++open_ifs_;
        ifs_.open(string(text(line.condition, at)));
        break;
    case CondLine::Kind::ElseIf: ifs_.next_condition(string(text(line.condition, at))); break;
    case CondLine::Kind::Else: ifs_.last_branch(); break;
    case CondLine::Kind::EndIf:
        if (open_ifs_ > 0) --open_ifs_;
        ifs_.close();
        break;
    }
    if (line.kind != CondLine::Kind::If) return;
    def(at).has_if = true;
    if (at.report) {
        report(Level::Warning, "if_block",
               ".if block: the query layer does not evaluate conditions, so its answers hold "
               "the statements of all branches",
               loc(at, line.pos.line));
    }
}

void Lowering::protected_region(const ProtectedRegion& region, const Place& at) {
    db_.has_protected = true;
    ++protected_regions_;
    report(Level::Warning, "protected_region",
           "lines " + std::to_string(region.first_line) + "-" + std::to_string(region.last_line) +
               " of " + db_.files[at.file].path +
               ": protected (`.prot`), not parsed; definitions, elements and counts inside are "
               "missing",
           loc(at, region.first_line));
}

// An `.end` line in a file that is not the top file. HSPICE warns
// `'.end' can not exist in include/lib files, ignored`.
void Lowering::end_in_include(std::uint32_t line, const Place& at) {
    report(Level::Warning, "end_in_include",
           "`.end` in \"" + db_.files[at.file].path +
               "\", which is an included file (or a `.lib` section): HSPICE ignores it, with a "
               "warning, and reads the lines after it. So does the loader",
           loc(at, line));
}

// ------------------------------------------------- `.subckt` and `.param`

// Adds the definition `subckt` inside the definition of `at`, and lowers
// its body.
void Lowering::subckt(const Subckt& subckt, const Place& at) {
    string_view name_text = text(subckt.name, at);
    LocIdx place = loc(at, subckt.name.line);
    if (at.depth >= kMaxNesting) {
        // only a chain of includes gets here: the parser limits each file
        if (at.report) {
            report(Level::Error, "nesting_too_deep",
                   "`" + string(name_text) + "` is nested deeper than " +
                       std::to_string(kMaxNesting) +
                       " definitions (through `.include` lines): its definition is skipped",
                   place);
        }
        return;
    }
    Def d;
    d.name = db_.names.intern(name_text);
    d.parent = at.def == kRoot ? kNoDef : at.def;
    d.loc = place;
    d.alter = alter_;
    d.text = TextRef{at.file, static_cast<std::uint32_t>(subckt.text.start),
                     static_cast<std::uint32_t>(subckt.text.end())};
    d.text_line = loc(at, subckt.text.line).line;
    d.ports.reserve(subckt.ports.size());
    for (Span port : subckt.ports) d.ports.push_back(intern(port, at));
    d.defaults.reserve(subckt.params.size());
    for (const KeyValue& p : subckt.params) d.defaults.push_back(key_value(p, at));
    if (at.report) {
        for (const ParamDef& p : d.defaults) {
            if (p.has_text) quote_check(p.text, p.loc);
        }
    }
    DefId id{static_cast<std::uint32_t>(db_.defs.size())};
    Sym name = d.name;
    db_.defs.push_back(std::move(d));
    def_sites_.push_back(site_);
    db_.def(at.def).nested.push_back(id);
    // a definition in an `.alter` block is not one of the first run
    if (alter_ == 0) {
        const bool is_first = db_.def_index.insert(def_key(at.def, name), id.index);
        if (!is_first) duplicate_subckt(id, db_.def_named(at.def, name), at.def);
    }
    // the `.if` blocks of the parent are not open in the body
    std::uint32_t parent_ifs = open_ifs_;
    IfChain parent_chain = std::move(ifs_);
    open_ifs_ = 0;
    ifs_ = IfChain();
    scope(subckt.body, Place{at.file, id, at.depth + 1, at.report});
    open_ifs_ = parent_ifs;
    ifs_ = std::move(parent_chain);
    free_spare_room(db_.def(id));
}

// Records that `duplicate` has the name of `first`, in the same scope.
// HSPICE rejects the deck, at the top level and inside a definition. The
// message names the two include lines when one definition is read twice.
void Lowering::duplicate_subckt(DefId duplicate, DefId first, DefId parent) {
    LocIdx place = db_.def(duplicate).loc;
    db_.def(duplicate).dup_of = first;
    Def& f = db_.def(first);
    if (!f.has_dup) f.first_dup = place;
    f.has_dup = true;
    string what = twice_or_first(f.loc, place, def_sites_[first.index], def_sites_[duplicate.index]);
    string message = "duplicated subckt definition `" + def_name(db_, duplicate) + "` (" + what +
                     "): HSPICE rejects this deck";
    if (parent == kRoot) {
        message += " (golden `dup_subckt`)";
    } else {
        message += ", also for two definitions with one name inside `" + def_name(db_, parent) +
                   "` (golden `hier_dup_nested`)";
    }
    message += ". Queries use the first definition";
    report(Level::Error, "duplicate_subckt", std::move(message), place);
}

void Lowering::param(const KeyValue& param, const Place& at) {
    ParamDef p = key_value(param, at);
    if (at.report && p.has_text) quote_check(p.text, p.loc);
    def(at).params.push_back(p);
}

// Keeps a `.global` node of the first run.
void Lowering::global(Span name, const Place& at) {
    if (alter_ != 0) return;
    Sym sym = intern(name, at);
    if (globals_seen_.insert(sym.index).second) db_.globals.push_back(sym);
}

// ---------------------------------------------------------------- shared

std::string Lowering::loc_text(LocIdx loc) const {
    return query::loc_text(db_, loc);
}

void Lowering::report(Level level, const char* code, std::string message) {
    db_.diags.push_back(diag(level, code, std::move(message)));
}

void Lowering::report(Level level, const char* code, std::string message, LocIdx loc) {
    db_.diags.push_back(diag(level, code, std::move(message), loc));
}

ParamDef Lowering::key_value(const KeyValue& param, const Place& at) {
    Sym name = intern(param.key, at);
    std::size_t from = 0;
    bool has_from = value_start(text(at), param.key.end(), from);
    return value_param(name, param.value, param.key.line, has_from, from, at);
}

ParamDef Lowering::value_param(Sym name, const Value& value, std::uint32_t line, bool has_from,
                               std::size_t from, const Place& at) {
    ParamDef p;
    p.name = name;
    p.alter = alter_;
    p.loc = loc(at, line);
    if (value.is_expr()) {
        Span span = value.as_expr();
        p.has_text = true;
        p.text = TextRef{at.file, static_cast<std::uint32_t>(span.start),
                         static_cast<std::uint32_t>(span.end())};
        p.has_num = whole_number(text(span, at), p.num);
        p.loc = loc(at, span.line);
    } else if (value.is_number()) {
        p.has_num = true;
        p.num = value.as_number();
        TextRange token;
        if (has_from && number_token(text(at), from, p.num, token)) {
            p.has_text = true;
            p.text = TextRef{at.file, static_cast<std::uint32_t>(token.start),
                             static_cast<std::uint32_t>(token.end)};
        }
    }
    return p;
}

} // namespace spice::query
