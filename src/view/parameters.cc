#include "view/parameters.h"

#include <algorithm>
#include <unordered_set>

#include "hier/reads.h"
#include "netlist/level_walk.h"
#include "scan/values.h"
#include "spice/levels.h"
#include "text/chars.h"
#include "view/navigator.h"

namespace spice::view {

using std::string;
using std::string_view;
using Values = std::vector<Parameters::Value>;

namespace {

Parameters::Value value_of(const SourceFile& file, const KeyValue& p, EvalResult number) {
    Parameters::Value one;
    one.name = text_of(file.text, p.key);
    one.text = text_of(file.text, p.value.written());
    one.is_plain = number.ok && p.value.is_number() && p.value.as_number() == number.value;
    one.number = std::move(number);
    return one;
}

// `around`: the level of the line; `inside`: the instance that it makes
Values values_of(const ElementLine& line, const ParamScope& around, const ParamScope& inside) {
    Values all;
    for (const KeyValue& p : line.subckt_call().params) {
        const string_view name = line.text(p.key);
        all.push_back(
            value_of(*line.file, p,
                     is_multiplier(name) ? instance_multiplier(line, around) : inside.get(name)));
    }
    return all;
}

bool has(const Values& all, string_view name) {
    return std::any_of(all.begin(), all.end(), [&](const Parameters::Value& one) {
        return equals_ignore_case(one.name, name);
    });
}

// The text of a definition, with its quotes
string_view written_at(const Origin& at) {
    const string_view text = at.file->text;
    const auto is_quote = [&](std::size_t k) {
        return k < text.size() && (text[k] == '\'' || text[k] == '"');
    };
    const std::size_t start = at.value.start, end = at.value.end();
    return start > 0 && is_quote(start - 1) && is_quote(end)
               ? text.substr(start - 1, end - start + 2)
               : text.substr(start, end - start);
}
// How many levels, from the top on, a name in the text of a definition of `level` is looked for in:
// the line of an instance is in the level above it
std::size_t levels_for(const Origin& at, std::size_t level) {
    return at.kind == Origin::Kind::Override ? level : level + 1;
}

} // namespace

const InstancePath& Parameters::path() {
    if (!path_.empty()) return path_;
    path_.push_back(level_of(session_.top(), session_.netlist()));
    const auto enter = [&](const SubcktDef& def, const ElementLine* line) {
        path_.push_back(level_of(levels_.emplace_back(instance_scope(here(), def, line)), def));
    };
    if (const SubcktDef* top = circuit_.cells[at_.start].def;
        top != nullptr) { // (a cell that a path starts with)
        for (const SubcktDef* around : text_parents(*top)) enter(*around, nullptr);
        enter(*top, nullptr);
    }
    for (const Call* call : at_.way) enter(*circuit_.cells[call->cell].def, call->line);
    return path_;
}

Values Parameters::given(const Call& call) {
    const LevelScope inside = instance_scope(here(), *circuit_.cells[call.cell].def, call.line);
    return values_of(*call.line, here(), inside.scope);
}

Values Parameters::own_line() {
    if (at_.way.empty()) return {};
    return values_of(*at_.way.back()->line, *path()[path().size() - 2].scope, here());
}

Values Parameters::own() {
    Values all = own_line();
    if (const SubcktDef* def = at_.cell->def; def != nullptr) {
        for (const KeyValue& p : def->def->params) {
            if (const string_view name = text_of(def->file->text, p.key); !has(all, name)) {
                all.push_back(value_of(*def->file, p, here().get(name)));
            }
        }
    }
    return all;
}

std::vector<string> Parameters::names(const SourceFile* first) {
    std::vector<string> all;
    std::unordered_set<string> seen;
    const auto add = [&](string_view name) {
        if (!is_multiplier(name) && seen.insert(ascii_lower(name)).second) all.emplace_back(name);
    };
    for (const Value& one : own()) add(one.name);
    const PathLevel& level = path().back();
    const std::vector<const Item<KeyValue>*> lines =
        in_order(*level.level, *level.branches, &Level::params, &BlockPlace::params);
    for (const bool is_first : {true, false}) {
        for (const Item<KeyValue>* param : lines) {
            if ((param->file == first) == is_first) add(param->text((*param)->key));
        }
    }
    return all;
}

// The names in small letters. There can be more of them than those that are read
std::vector<string> Parameters::read_from_above() {
    InstancePath around = path();
    around.pop_back();
    ReadFinder finder(session_.netlist().top, here().parhier());
    if (const Reads* reads = finder.reads_on_path(*at_.cell->def, around); reads != nullptr) {
        return reads->outside;
    }
    // It is not known (a function of a cell reads something, too): all that the levels around it
    // have
    std::vector<string> all;
    const auto add = [&](const SourceFile& file, const KeyValue& p) {
        all.push_back(ascii_lower(text_of(file.text, p.key)));
    };
    for (std::size_t k = 1; k < around.size(); ++k) {
        const SubcktDef& def = *around[k].def;
        for (const KeyValue& p : def.def->params) add(*def.file, p);
        for_each_branch(def.body, [&](const Level& level) {
            for (const Item<KeyValue>& p : level.params) add(*p.file, *p);
        });
    }
    for (const Call* call : at_.way) {
        for (const KeyValue& p : call->line->subckt_call().params) {
            if (!is_multiplier(call->line->text(p.key))) add(*call->line->file, p);
        }
    }
    return all;
}

// Has the cell a value of its own for this name, whatever the levels around it have? (A text that
// reads its own name, `.param w='w*2'`, reads it there)
bool Parameters::sets_itself(const string& name) {
    EvalResult own;
    Origin at;
    if (here().parhier() == ParHier::Global || !here().own(name, own, at)) return false;
    Trace trace;
    (void)here().get(name, &trace);
    const std::size_t height = path().size() - 1;
    return std::none_of(trace.steps.begin(), trace.steps.end(), [&](const TraceStep& step) {
        return step.kind == TraceStep::Kind::Read && step.name == name && step.height < height;
    });
}

// `str(s)`, where `s` is a text of one of the first `count` levels: that text. Else it stays
string_view Parameters::text_behind(string_view text, std::size_t count) {
    for (std::size_t most = 0; most < 100; ++most) {
        const string_view name = starts_with_ignore_case(text, "str(") && text.back() == ')'
                                     ? trim(text.substr(4, text.size() - 5))
                                     : string_view();
        if (name.empty() || name[0] == '\'' || name[0] == '"') return text;
        const auto level = [&](std::size_t k) {
            return here().parhier() == ParHier::Global ? k : count - 1 - k;
        };
        EvalResult value;
        Origin at;
        std::size_t k = 0;
        while (k < count && !path()[level(k)].scope->own(name, value, at)) ++k;
        const string_view behind =
            k == count || at.file == nullptr ? string_view() : written_at(at);
        if (behind.empty()) return text; // (a number of a `.data` block has no text)
        text = behind;
        count = levels_for(at, level(k));
    }
    return text;
}

Values Parameters::alone() {
    Values all;
    for (Value& one :
         own_line()) { // (of two values with one name the last one counts, and both have it here)
        if (has(all, one.name)) continue;
        if (!one.number.ok) one.text = text_behind(one.text, path().size() - 1);
        all.push_back(std::move(one));
    }
    if (at_.cell->def == nullptr) return all;
    const InstancePath& levels = path();
    const bool is_outer_first = here().parhier() == ParHier::Global;
    for (const string& name : read_from_above()) {
        if (has(all, name) || sets_itself(name)) continue;
        // The level with the definition that counts for one that reads the name in this instance
        const auto defines = [&](std::size_t k) { return levels[k].scope->defines(name); };
        std::size_t from = 1, to = levels.size() - 1; // (those around it)
        while (from < to && !defines(from)) ++from;
        while (from < to && !defines(to - 1)) --to;
        const bool is_around = from < to, is_on_top = defines(0);
        if (is_on_top && (is_outer_first || !is_around)) {
            continue; // (the `.param` line is there, too)
        }
        const std::size_t level = !is_around ? 0 : is_outer_first ? from : to - 1;
        EvalResult own;
        Origin at;
        if (is_around ? !levels[level].scope->own(name, own, at)
                      : !(here().origin_of(name, at) && at.kind == Origin::Kind::Sweep)) {
            continue; // (a name that only a `.data` block has)
        }
        if (at.file == nullptr) continue;
        Value one;
        one.name = text_of(at.file->text, at.key);
        one.number = here().get(name);
        one.text =
            one.number.ok ? written_at(at) : text_behind(written_at(at), levels_for(at, level));
        all.push_back(std::move(one));
    }
    for (Value& one : all) {
        Trace trace;
        if (!is_multiplier(one.name)) (void)here().get(one.name, &trace);
        // (`opt1(…)` has a nominal value, too: an optimization starts with it)
        for (const TraceStep& step : trace.steps) {
            one.is_warm |= step.name == "temper",
                one.is_random |= step.kind == TraceStep::Kind::Nominal && is_statistical(step.name);
        }
    }
    return all;
}

bool Parameters::keeps_branches(const Values& alone) {
    const SubcktDef& def = *at_.cell->def;
    if (def.body.blocks.empty()) return true;
    ParamScope there = path().front().scope->child(nullptr, &def);
    (void)there.use_shared(&def); // (path() has made an instance of it)
    for (const Value& one : alone) {
        if (!is_multiplier(one.name)) {
            there.pass(one.name,
                       one.number.ok ? ValueRef::of_number(one.number.value)
                                     : ValueRef::of_expr(one.text),
                       {});
        }
    }
    ActiveBranches active;
    activate(there, def.body, active);
    return active.branches == *path().back().branches;
}

} // namespace spice::view
