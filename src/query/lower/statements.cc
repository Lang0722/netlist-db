// The lowering of the dot statements: `.model`, `.param` functions,
// `.connect`, `.option` items, and the analysis and output commands.
#include <algorithm>

#include "command_names.h"
#include "models/options.h"
#include "query/lower/lowering.h"
#include "query/netkey.h"
#include "query/show.h"
#include "spice/levels.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

// The commands that the parser keeps without an error. The queries use only
// `.temp` and `.hdl`.
constexpr string_view kAnalysis[] = {"tran", "op",    "dc",   "ac",      "temp",
                                     "print", "probe", "meas", "measure", "hdl",
                                     "save",  "tf",    "noise", "sens",   "four"};

// Their sweeps get a caveat. Not `.step`: HSPICE P-2019.06 ignores it.
constexpr const char* kSweeping[] = {"dc", "tran", "ac", "noise"};

string_view type_name(ModelType type) {
    constexpr string_view names[] = {"amp", "c",   "core", "d",   "l", "njf", "nmos", "npn",
                                     "opt", "pjf", "pmos", "pnp", "r", "u",   "w",    "s"};
    return names[static_cast<std::size_t>(type)];
}

} // namespace

// ----------------------------------------------------------- `.if` chain

void IfChain::open(std::string condition) {
    starts.push_back(conditions.size());
    conditions.push_back(IfCondition{std::move(condition), true});
    branch = ConnectDef::kNoBranch;
}

void IfChain::next_condition(std::string text) {
    if (starts.empty()) return;
    last_branch();
    conditions.push_back(IfCondition{std::move(text), true});
}

void IfChain::last_branch() {
    if (starts.empty()) return;
    // the branch before this line is not taken
    if (!conditions.empty()) conditions.back().wanted = false;
    branch = ConnectDef::kNoBranch;
}

void IfChain::close() {
    if (!starts.empty()) {
        conditions.resize(starts.back());
        starts.pop_back();
    }
    branch = ConnectDef::kNoBranch;
}

// --------------------------------------------------------------- `.model`

// A second card of one name in one scope is an error, also when read twice
// (golden `inc_twice_params`).
void Lowering::model(const Model& model, const Place& at) {
    std::size_t first = def(at).card_params.size();
    for (const KeyValue& param : model.params) {
        ParamDef p = key_value(param, at);
        def(at).card_params.push_back(compact(p));
    }
    ModelDef card;
    card.params = Range32{static_cast<std::uint32_t>(first),
                          static_cast<std::uint32_t>(def(at).card_params.size())};
    if (model.type == ModelType::Unknown) {
        card.kind = intern(model.type_text, at);
    } else {
        // the type as the deck spells it: the word after the name
        string_view type = type_name(model.type);
        string_view file_text = text(at);
        std::size_t word = 0;
        bool spelled = next_token(file_text, model.name.end(), word) &&
                       equals_ignore_case(file_text.substr(word, type.size()), type);
        card.kind = spelled ? db_.names.intern(file_text.substr(word, type.size()))
                            : db_.names.builtin(type);
    }
    card.name = intern(model.name, at);
    card.loc = loc(at, model.name.line);
    card.alter = alter_;
    // the last `level` key wins
    for (const KeyValue& param : model.params) {
        if (!equals_ignore_case(text(param.key, at), "level")) continue;
        bool number = param.value.is_number();
        card.level_key = number ? ModelDef::LevelKey::Number : ModelDef::LevelKey::NotNumber;
        card.level = number ? param.value.as_number() : 0;
    }
    if (alter_ == 0) first_card(at.def, card.name, card.loc);
    def(at).models.push_back(card);
}

void Lowering::first_card(DefId def, Sym name, LocIdx loc) {
    auto added = first_cards_.emplace(def_key(def, name), FirstCard{loc, site_});
    if (added.second) return;
    const FirstCard& first = added.first->second;
    report(Level::Error, "duplicate_model",
           "duplicated model definition `" + string(db_.name(name)) + "` (" +
               twice_or_first(first.loc, loc, first.site, site_) +
               "): HSPICE rejects this deck. Queries use the first definition",
           loc);
}

// ------------------------------------------------ `.param f(x)`, `.connect`

void Lowering::function(const ParamFunction& function, const Place& at) {
    FuncDef f;
    f.name = intern(function.name, at);
    f.args.reserve(function.args.size());
    for (Span arg : function.args) f.args.push_back(intern(arg, at));
    f.body = TextRef{at.file, static_cast<std::uint32_t>(function.body.start),
                     static_cast<std::uint32_t>(function.body.end())};
    f.loc = loc(at, function.name.line);
    f.alter = alter_;
    if (at.report) {
        quote_check(f.body, f.loc);
        if (f.args.empty()) {
            report(Level::Error, "func_no_args",
                   "the `.param` function `" + string(db_.name(f.name)) +
                       "` has no arguments: HSPICE P-2019.06 gives a syntax error at the empty "
                       "`()` and rejects the deck (golden `func_zero_args`). Write a `.param` "
                       "with no `()`",
                   f.loc);
        }
    }
    def(at).funcs.push_back(std::move(f));
}

// Only the warnings of a statement alone are given here; two ports of one
// definition are checked on instance paths (`check_forms`).
void Lowering::connect(const Connect& connect, const Place& at) {
    ConnectDef c;
    c.node1 = intern(connect.node1, at);
    c.node2 = intern(connect.node2, at);
    c.loc = loc(at, connect.node1.line);
    c.alter = alter_;
    if (!ifs_.starts.empty()) {
        if (ifs_.branch == ConnectDef::kNoBranch) {
            ifs_.branch = static_cast<std::uint32_t>(db_.if_branches.size());
            db_.if_branches.push_back(IfBranch{at.def, ifs_.conditions});
        }
        c.branch = ifs_.branch;
    }
    Sym dotted;
    ConnectProblem problem = connect_problem(db_, at.def, c, dotted);
    def(at).connects.push_back(c);
    if (!at.report || alter_ != 0) return;

    const char* code = "";
    string what;
    if (problem == ConnectProblem::SameNode) {
        code = "connect_same_node";
        what = "`.connect` of a node to itself " + def_place(db_, at.def) +
               ": it joins nothing, and answers ignore it, as HSPICE does (decks "
               "`connect_same_node`, `connect_case` of `scripts/hspice_kit/connect`)";
    } else if (problem == ConnectProblem::Hierarchical) {
        string node(db_.name(dotted));
        code = "connect_hier_name";
        what = "`.connect` names `" + node + "`, a name with a `.` " + def_place(db_, at.def) +
               ": the HSPICE manual allows only nodes of one level (the main circuit or one "
               "subckt), and HSPICE joins nothing for `.connect m x1.n` at the top level, with "
               "no message (deck `connect_hier_name` of `scripts/hspice_kit/connect`). Answers "
               "read `" + node +
               "` as a node name of this level, as written, so they join it only when an "
               "element line of this level names it";
    } else {
        return;
    }
    report(Level::Warning, code,
           what + ". Line: `" + line_at(text(at), connect.node1.start) + "`", c.loc);
}

// --------------------------------------------------------------- `.option`

// `parhier`, `tnom` and the bin options are read at the top level only, as
// the model selector reads them.
void Lowering::option(const Option& option, const Place& at) {
    Sym name = intern(option.name, at);
    ParamDef p;
    if (option.value.is_set()) {
        std::size_t from = 0;
        bool has_from = value_start(text(at), option.name.end(), from);
        p = value_param(name, option.value, option.name.line, has_from, from, at);
    } else {
        p.name = name;
        p.loc = loc(at, option.name.line);
        p.alter = alter_;
    }
    if (at.def == kRoot && alter_ == 0) {
        string_view written = text(option.name, at);
        if (equals_ignore_case(written, "parhier")) parhier(p, at);
        if (equals_ignore_case(written, "tnom") && p.has_num) {
            db_.has_tnom = true;
            db_.tnom = p;
        }
        bin_option(option, at);
    }
    db_.options.push_back(p);
}

void Lowering::parhier(const ParamDef& option, const Place& at) {
    string_view value;
    if (option.has_text) value = trim_end(trim_start(db_.text(option.text)));
    // `.option parhier` alone means `local`
    if (value.empty() || equals_ignore_case(value, "local")) {
        db_.parhier = Parhier::Local;
    } else if (equals_ignore_case(value, "global")) {
        db_.parhier = Parhier::Global;
    } else if (at.report) {
        report(Level::Warning, "bad_option_value",
               "`.option parhier=" + string(value) +
                   "`: the value is not `local` or `global`, so it is ignored",
               option.loc);
    }
}

// As the model selector: only a plain number sets `scale`, `scalm`, `defl`
// and `defw`; `wnflag` is set alone, by a number, or by a number in quotes.
void Lowering::bin_option(const Option& option, const Place& at) {
    string_view name = text(option.name, at);
    constexpr string_view numbers[] = {"scale", "scalm", "defl", "defw"};
    for (std::size_t k = 0; k < 4; ++k) {
        if (!equals_ignore_case(name, numbers[k])) continue;
        if (option.value.is_number()) {
            bins_.has_number[k] = true;
            bins_.number[k] = option.value.as_number();
        }
        return;
    }
    if (!equals_ignore_case(name, "wnflag")) return;
    string_view value_text;
    if (option.value.is_expr()) value_text = text(option.value.as_expr(), at);
    bool flag = false;
    if (wnflag_item(option.value, value_text, flag)) {
        bins_.has_wnflag = true;
        bins_.wnflag = flag;
    }
}

// ----------------------------------------------------------- the commands

void Lowering::command(const Command& command, const Place& at) {
    string_view name = text(command.name, at);
    LocIdx place = loc(at, command.name.line);
    if (alter_ == 0) {
        for (const char* sweeping : kSweeping) {
            if (equals_ignore_case(name, sweeping)) record_sweeps(sweeping, command, place, at);
        }
    }
    // `.te` and `.temperature` are `.temp`
    string canonical = command_of(name);
    const string_view* known = std::find(std::begin(kAnalysis), std::end(kAnalysis), canonical);
    if (known == std::end(kAnalysis)) return;
    // a `.hdl` line of an `.alter` block is not in the first run
    if (*known == "hdl" && alter_ == 0) db_.hdl = true;
    if (*known == "temp") temp(command, place, at);
    if (!at.report) return;
    if ((*known == "print" || *known == "probe") && has_braces(text(at), command.name.start)) {
        report(Level::Warning, "braces_output",
               "HSPICE P-2019.06 reads `{` and `}` as `[` and `]`: it ignores this `." +
                   string(name) +
                   "` output (a syntax error, or an output of a node such as `[a]` that it does "
                   "not find), with a warning, and runs the deck. Line: `" +
                   line_at(text(at), command.name.start) + "`",
               place);
    }
    auto counted = std::find_if(analysis_counts_.begin(), analysis_counts_.end(),
                                [&](const AnalysisCount& c) { return c.command == *known; });
    if (counted == analysis_counts_.end()) {
        analysis_counts_.push_back(AnalysisCount{*known, 1, place, db_.diags.size()});
    } else {
        ++counted->count;
    }
}

// Keeps the first value, or warns when there is none
void Lowering::temp(const Command& command, LocIdx place, const Place& at) {
    string_view name = text(command.name, at);
    Value first;
    if (command.tokens.empty()) {
        // The parser gives no words for `.temp 50,75`: `first_temp` holds the
        // HSPICE rule, shared with the model selector.
        string_view raw = text(command.raw, at);
        string_view word = first_temp(raw);
        if (!word.empty()) {
            std::size_t start =
                command.raw.start + static_cast<std::size_t>(word.data() - raw.data());
            first = Value::expr(Span(start, start + word.size(), command.raw.line));
        }
    } else if (command.tokens.front().kind == Token::Kind::Value) {
        first = command.tokens.front().value;
    }
    if (first.is_set()) {
        // `.TEMP` spells the name `temp`
        Sym temp = db_.names.intern(name);
        db_.temps.push_back(
            value_param(temp, first, command.name.line, true, command.name.end(), at));
    } else if (at.report) {
        report(Level::Warning, "temp_not_read",
               "the `." + string(name) +
                   "` line has no value that the loader reads, so it gives no temperature. "
                   "Write `.temp 25`. Line: `" +
                   line_at(text(at), command.name.start) + "`",
               place);
    }
}

// Inserts each command's diagnostic at the place of its first line
void Lowering::write_analysis_counts() {
    // in order of first lines, so each earlier insert shifts the place by one
    for (std::size_t k = 0; k < analysis_counts_.size(); ++k) {
        const AnalysisCount& c = analysis_counts_[k];
        Diag d;
        d.level = Level::Info;
        d.code = "analysis_commands";
        d.message = std::to_string(c.count) + " `." + string(c.command) + "` " +
                    plural(c.count, "line", "lines") +
                    ": analysis and output commands are not simulated by the queries";
        if (c.command == "temp") {
            d.message += " (its first value is the temperature that `temper` gives)";
        }
        d.has_loc = true;
        d.loc = c.loc;
        db_.diags.insert(db_.diags.begin() + static_cast<std::ptrdiff_t>(c.at + k), std::move(d));
    }
}

} // namespace spice::query
