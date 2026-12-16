#include "query/params/resolver.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "query/expr/builtins.h"
#include "query/other_runs.h"
#include "query/params/format.h"
#include "query/params/reasons.h"
#include "query/show.h"
#include "query/text.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

std::uint64_t mixed(std::uint64_t hash, std::uint64_t value) {
    return (hash ^ value) * 0x9E3779B97F4A7C15ull;
}

std::uint64_t name_key(std::size_t level, Sym name) {
    return (static_cast<std::uint64_t>(level) << 32) | name.index;
}

// The height of the tree `expr`
std::size_t height(const Expr& expr) {
    std::size_t below = 0;
    for (const Expr& part : expr.parts) below = std::max(below, height(part));
    return 1 + below;
}

Evaluated failed(string why) { return {Outcome::failed(Fail::reason(std::move(why))), {}}; }

// A limit of the budget stopped the evaluation, for the reason `why`
Evaluated over_limit(const char* why) {
    Evaluated evaluated{Outcome::failed(Fail::limit(why)), {}};
    evaluated.frame.taint.limit = true;
    return evaluated;
}

} // namespace

std::size_t Resolver::KeyHash::operator()(const DefKey& key) const {
    const List& list = key.at.list;
    std::uint64_t hash = mixed(static_cast<std::uint64_t>(list.kind), list.def.index);
    hash = mixed(hash, (static_cast<std::uint64_t>(list.elem) << 32) | key.at.pos);
    return static_cast<std::size_t>(mixed(hash, key.level));
}

std::size_t Resolver::KeyHash::operator()(const CallKey& key) const {
    std::uint64_t hash = mixed(key.level, key.name.index);
    for (std::uint64_t arg : key.args) hash = mixed(hash, arg);
    return static_cast<std::size_t>(hash);
}

Resolver::Resolver(const Database& db, std::vector<Scope> scopes)
    : db_(db), scopes_(std::move(scopes)), index_(db, budget_),
      funcs_(db, scopes_, index_, budget_) {
    if (!db.names.find("m", m_)) m_ = kNoSym;
}

// The definition of `name` at the level `level` alone: `I`, then `L`,
// then `D`; the last one of each kind.
Candidate Resolver::at_level(std::size_t level, Sym name) {
    const Scope& scope = scopes_[level];
    auto candidate = [&](StepKind kind, const Listed& found) {
        return Candidate{kind, level, found.at, found.param};
    };
    if (scope.x.is_set() && name != m_) {
        // evaluated in the scope of the new instance (golden
        // `ovr_scope_local`, `ovr_scope_child_global`)
        Listed found = index_.override_of(scope.x.holder, scope.x.elem, name);
        if (found.param != nullptr) return candidate(StepKind::InstanceOverride, found);
    }
    Listed local = index_.local_param(scope.def, name);
    if (local.param != nullptr) {
        return candidate(scope.def == kRoot ? StepKind::GlobalParam : StepKind::LocalParam, local);
    }
    return candidate(StepKind::SubcktDefault, index_.default_of(scope.def, name));
}

Candidate Resolver::find(std::size_t level, Sym name) {
    if (db_.parhier == Parhier::Global) {
        for (std::size_t j = 0; j <= level; ++j) {
            Candidate found = at_level(j, name);
            if (found.param != nullptr) return found;
        }
    } else {
        for (std::size_t j = level + 1; j-- > 0;) {
            Candidate found = at_level(j, name);
            if (found.param != nullptr) return found;
        }
    }
    return {};
}

Val Resolver::resolve(std::size_t level, Sym name) {
    budget_.step(1);
    const std::uint64_t at_name = name_key(level, name);
    if (auto known = by_name_.find(at_name); known != by_name_.end()) {
        return known->second.memoized();
    }
    const Candidate winner = find(level, name);
    if (winner.param == nullptr) {
        const Fail fail = Fail::reason(reasons::undefined(db_, db_.name(name)));
        Val none = Val::plain(Outcome::failed(fail));
        by_name_.emplace(at_name, none);
        return none;
    }
    const DefKey key = winner.key();
    if (auto known = by_def_.find(key); known != by_def_.end()) {
        Val value = known->second.memoized();
        by_name_.emplace(at_name, value);
        return value;
    }
    for (std::size_t at = 0; at < entered_.size(); ++at) {
        // not memoized: each name in the cycle gets this reason
        if (entered_[at].key == key) return cycle(at, name);
    }
    Evaluated evaluated = evaluate(winner, name);
    for (string& caveat : definition_caveats(winner, name)) {
        evaluated.frame.caveats.push_back(std::move(caveat));
    }
    Val value = record(winner, name, std::move(evaluated));
    if (value.taint.memoizable(value.value.ok)) {
        by_def_.emplace(key, value.memoized());
        by_name_.emplace(at_name, value.memoized());
    }
    return value;
}

// The value of the cycle that `name` closes, met again at the place `at`
// of the definitions being evaluated: its names, and the override where
// it closes. HSPICE computes the values passed on a line in the order of
// the line (decks `q_cycle_swap*`), so the cycle closes at the first one
// on the line (the overrides at one level are of one X line): of the
// level of the outermost override of the cycle.
Val Resolver::cycle(std::size_t at, Sym name) const {
    Fail fail;
    fail.kind = Fail::Kind::Cycle;
    std::vector<string> names;
    for (std::size_t i = at; i < entered_.size(); ++i) {
        const Entered& entered = entered_[i];
        names.emplace_back(db_.name(entered.name));
        if (!entered.is_override) continue;
        if (!fail.closes) {
            fail.closes = true;
            fail.closes_at = entered.key;
        } else if (entered.key.level == fail.closes_at.level &&
                   entered.key.at.pos < fail.closes_at.at.pos) {
            fail.closes_at = entered.key;
        }
    }
    names.emplace_back(db_.name(name));
    fail.why = reasons::cycle(names);
    Val value = Val::plain(Outcome::failed(std::move(fail)));
    value.taint.cycle = true;
    return value;
}

// The value of the text of `candidate`, the definition of `name`. A value
// passed whose text leads back to it through other names (`a='c*k'` with
// `.param c='a*3'`), so that the cycle closes at it, is computed, as a
// whole, one level up. This is the measured rule (decks `q_cycle_pass_*`,
// `q_cycle_text_*`). The frame has what both evaluations met.
Evaluated Resolver::evaluate(const Candidate& candidate, Sym name) {
    const DefKey key = candidate.key();
    const bool is_override = candidate.kind == StepKind::InstanceOverride;
    const bool is_default =
        candidate.kind == StepKind::LocalParam || candidate.kind == StepKind::SubcktDefault;
    const Statistical statistical = is_override ? Statistical::Rejected : Statistical::Allowed;
    const Text kind = is_override  ? Text::override_of(name)
                      : is_default ? Text::default_of(name)
                                   : Text::body();
    entered_.push_back({key, name, is_override});
    Evaluated evaluated = eval_param(*candidate.param, candidate.level, statistical, kind);
    const Fail& fail = evaluated.value.fail;
    if (!evaluated.value.ok && fail.kind == Fail::Kind::Cycle && fail.closes &&
        fail.closes_at == key && candidate.level > 0) {
        const Taint met = evaluated.frame.taint;
        evaluated = eval_param(*candidate.param, candidate.level - 1, statistical, Text::body());
        evaluated.frame.taint.merge(met);
    }
    entered_.pop_back();
    return evaluated;
}

// The caveats of the definition `candidate` of `name` that do not come
// from its text: the `.alter` blocks and the sweeps that change it.
std::vector<string> Resolver::definition_caveats(const Candidate& candidate, Sym name) {
    std::vector<string> caveats;
    // under LOCAL a definition below the top level wins in every run over
    // a top-level `.param` of an `.alter` block
    if (db_.parhier != Parhier::Local || candidate.level == 0) {
        for (const AlterParam& altered : index_.alter_params(name)) {
            caveats.push_back(
                reasons::param_altered(db_.name(name), altered.alter, loc_text(db_, altered.loc)));
        }
    }
    // a sweep changes the top-level `.param`
    if (candidate.kind == StepKind::GlobalParam) {
        for (string& caveat : swept_caveats(db_, name)) caveats.push_back(std::move(caveat));
    }
    return caveats;
}

// The node of the definition `candidate` of `name`, whose evaluation gave
// `evaluated`; the value keeps what the evaluation met.
Val Resolver::record(const Candidate& candidate, Sym name, Evaluated evaluated) {
    ChainStep step;
    step.kind = candidate.kind;
    step.scope = scopes_[candidate.level].path;
    step.name = string(db_.name(name));
    step.text = param_shown(db_, *candidate.param);
    step.has_value = evaluated.value.ok;
    step.value = evaluated.value.number;
    step.has_loc = true;
    step.loc = loc_of(db_, candidate.param->loc);
    const Taint taint = evaluated.frame.taint;
    const std::uint32_t node = graph_.add(std::move(step), std::move(evaluated.frame));
    return {std::move(evaluated.value), node, taint};
}

Evaluated Resolver::eval_param(const ParamDef& param, std::size_t level, Statistical statistical,
                               Text text) {
    if (param.has_num) {
        // as for a number in an expression
        if (std::isfinite(param.num)) return {Outcome::of(param.num), {}};
        return failed(reasons::number_out_of_range(param_shown(db_, param)));
    }
    if (!param.has_text) return failed(reasons::kNoValue);
    return eval_text(span_text(db_, param.text), level, {}, statistical, text);
}

Outcome Resolver::eval_word(string_view word, std::size_t level) {
    Evaluated evaluated = eval_text(word, level, {}, Statistical::Rejected, Text::body());
    graph_.top().take(std::move(evaluated.frame));
    return std::move(evaluated.value);
}

// The view of the evaluator on the names at one level. It keeps the
// reason of a name or a call that has no value, as it is: a cycle keeps
// where it closes through any number of nested texts.
class Resolver::LevelEnv final : public Env {
  public:
    LevelEnv(Resolver& resolver, std::size_t level, const std::vector<Argument>& args, Text kind)
        : resolver_(resolver), level_(level), args_(args), kind_(kind) {}

    Fail fail; // why the last name or call had no value

    bool var(string_view name, double& value) override {
        // an argument hides a parameter of the same name
        for (const Argument& arg : args_) {
            if (arg.name == name) {
                value = arg.value;
                return true;
            }
        }
        Resolver& r = resolver_;
        Sym sym;
        const bool known = r.db_.names.find(name, sym);
        // `time` and `hertz` with no `.param` of the name read 0 in a
        // value, as measured (decks `p_time_in_expr`, `sv_hertz*`)
        if ((name == "time" || name == "hertz") &&
            (!known || r.find(level_, sym).param == nullptr)) {
            r.graph_.top().caveats.push_back(reasons::reads_zero(name));
            value = 0;
            return true;
        }
        if (name == "temper") return read(r.temperature(), value);
        if (!known) return fails(reasons::undefined(r.db_, name));
        if (kind_.is(Text::Kind::Override) && kind_.name == sym) {
            // `x1 a b cell w='w*3'`: `w` from the scope of the parent
            // (golden `ovr_self_local`); with none there, HSPICE rejects
            // the deck (golden `ovr_self_global`)
            if (r.find(level_ - 1, sym).param == nullptr) {
                return fails(reasons::override_self(name));
            }
            return read(r.resolve(level_ - 1, sym), value);
        }
        // A body `.param` or a default `c='c*2'` reads `c` from above, as
        // an override does. This is the measured rule (decks
        // `q_cycle_*_self*`). With no `c` above, it is a cycle.
        if (kind_.is(Text::Kind::Default) && kind_.name == sym && level_ > 0 &&
            r.find(level_ - 1, sym).param != nullptr) {
            return read(r.resolve(level_ - 1, sym), value);
        }
        return read(r.resolve(level_, sym), value);
    }

    Called user_fn(string_view name, const std::vector<double>& args, double& value) override {
        return resolver_.call(level_, name, args, kind_, value, fail);
    }

  private:
    // The frame of the text takes the node of `read_value` and what it
    // met; the value goes to the evaluator.
    bool read(const Val& read_value, double& value) {
        resolver_.graph_.top().read(read_value);
        if (!read_value.value.ok) {
            fail = read_value.value.fail;
            return false;
        }
        value = read_value.value.number;
        return true;
    }

    bool fails(string why) {
        fail = Fail::reason(std::move(why));
        return false;
    }

    Resolver& resolver_;
    std::size_t level_;
    const std::vector<Argument>& args_;
    Text kind_;
};

Evaluated Resolver::eval_text(string_view text, std::size_t level,
                              const std::vector<Argument>& args, Statistical statistical,
                              Text kind) {
    if (text.find_first_of("{}") != string_view::npos) return failed(reasons::kBraces);
    switch (quote_fault(text)) {
    case QuoteFault::None: break;
    case QuoteFault::CommentLine:
    case QuoteFault::ParenCommentLine: return failed(reasons::kCommentLine);
    case QuoteFault::Dollar: return failed(reasons::kDollar);
    }
    if (!budget_.take_eval()) return over_limit(reasons::kTooMuch);
    Expr expr;
    ExprError unreadable_at;
    if (!parse_expr(text, expr, unreadable_at)) {
        return failed(reasons::unreadable(cut_for_reason(text), to_string(unreadable_at)));
    }
    string rejected;
    if (rejected_calls(expr, level, statistical, kind, rejected)) return failed(rejected);
    const std::size_t tree_height = height(expr);
    if (!budget_.fits(entered_.size() + calling_.size(), tree_height)) {
        return over_limit(reasons::kTooDeep);
    }

    budget_.push_height(tree_height);
    graph_.open();
    LevelEnv env(*this, level, args, kind);
    double value = 0;
    std::vector<Caveat> caveats;
    EvalError error;
    const bool ok = eval(expr, env, value, caveats, error);
    Frame frame = graph_.close();
    budget_.pop_height(tree_height);

    if (!ok) {
        Fail fail = Fail::reason(error.message);
        if (error.kind == EvalError::Kind::Env) fail = std::move(env.fail);
        // the evaluator writes each number of a domain error in full
        // (`1e308 * 1e308`); the reason writes it short
        if (error.kind == EvalError::Kind::Domain) fail.why = short_numbers(error.message);
        return {Outcome::failed(std::move(fail)), std::move(frame)};
    }
    for (const Caveat& caveat : caveats) frame.caveats.push_back(caveat_text(caveat, frame));
    return {Outcome::of(value), std::move(frame)};
}

// Whether the calls of `expr`, at the level `level` in a text of the kind
// `kind`, give it no value, and why: a statistical function where
// `statistical` rejects it, or a call of a name that is neither a
// built-in nor a visible `.param` function.
bool Resolver::rejected_calls(const Expr& expr, std::size_t level, Statistical statistical,
                              Text kind, string& why) {
    // a `.param` function hides a built-in of its name (golden
    // `func_shadow_top`, `stat_user_func`)
    if (statistical == Statistical::Rejected) {
        auto is_user = [&](string_view name) { return funcs_.is_user(level, name, kind); };
        if (const Expr* call = statistical_call(expr, is_user)) {
            why = reasons::statistical_direct(call->name);
            return true;
        }
    }
    // the arguments of a call that is neither a built-in nor a `.param`
    // function are not parameters: `v(out)`, `i(v1)` (golden
    // `rcl_output_var`)
    if (const Expr* call = funcs_.unknown_call(expr, level, kind)) {
        why = reasons::not_visible(call->name);
        return true;
    }
    return false;
}

// The caveat of a note of the evaluator, in the evaluation of `frame`
string Resolver::caveat_text(const Caveat& caveat, Frame& frame) {
    switch (caveat.kind) {
    case Caveat::Kind::StatisticalNominal: return reasons::statistical_nominal(caveat.function);
    case Caveat::Kind::ResetToZero: return reasons::reset_to_zero(caveat.function, caveat.argument);
    case Caveat::Kind::Temper: break;
    }
    const Val temper = temperature();
    frame.taint.merge(temper.taint);
    if (!temper.value.ok) return reasons::kUsesTemperUnresolved;
    for (const ParamDef& temp : db_.temps) {
        if (temp.alter == 0) {
            return reasons::uses_temper(temper.value.number,
                                        reasons::temper_from_temp(loc_text(db_, temp.loc)));
        }
    }
    if (const ParamDef* tnom = tnom_option()) {
        return reasons::uses_temper(temper.value.number,
                                    reasons::temper_from_tnom(loc_text(db_, tnom->loc)));
    }
    return reasons::uses_temper(temper.value.number, reasons::kTemperDefault);
}

// Calls the function `name` (visible from the level `level` in a text of
// the kind `kind`, see `FuncLookup::find`) with `args`. The names in the
// body of a `.param` function, other than its arguments, are resolved
// where it is defined, not where it is called, and so are the functions
// that it calls (golden `func_free_local`, `func_nested_local`,
// `func_global_more`), with no creation-order rule. An argument hides a
// parameter of the same name (golden `sticky_lazy_local`: r11, x10.ry,
// x12.rz).
Env::Called Resolver::call(std::size_t level, string_view name, const std::vector<double>& args,
                           Text kind, double& value, Fail& fail) {
    auto fails = [&](string why) {
        fail = Fail::reason(std::move(why));
        return Env::Called::Failed;
    };
    Sym sym;
    if (!db_.names.find(name, sym)) {
        return is_builtin(name) ? Env::Called::NoFunction : fails(reasons::not_visible(name));
    }
    const Lookup found = funcs_.find(level, sym, kind);
    if (found.note != kNoNote && graph_.top().notes.insert(found.note).second) {
        graph_.top().caveats.push_back(funcs_.note_text(found.note));
    }
    if (found.kind == Lookup::Kind::Builtin) return Env::Called::NoFunction;
    if (found.kind == Lookup::Kind::Nothing) return fails(funcs_.note_text(found.why));

    const FuncDef& func = *found.func;
    const string_view shown = db_.name(func.name);
    if (func.args.size() != args.size()) {
        return fails(reasons::arity(shown, func.args.size(), args.size()));
    }
    CallKey key{static_cast<std::uint32_t>(found.level), sym, {}};
    for (double arg : args) {
        std::uint64_t bits;
        std::memcpy(&bits, &arg, sizeof bits);
        key.args.push_back(bits);
    }
    budget_.step(1 + args.size());
    Val result;
    if (auto known = by_call_.find(key); known != by_call_.end()) {
        result = known->second.memoized();
    } else {
        for (const Calling& calling : calling_) {
            if (calling.level == found.level && calling.name == sym) {
                return fails(reasons::calls_itself(shown));
            }
        }
        result = call_body(found.level, sym, func, args);
        // only a limit makes the value of a call depend on where the
        // evaluation started
        if (!result.taint.limit) by_call_.emplace(std::move(key), result.memoized());
    }
    graph_.top().read(result);
    if (!result.value.ok) {
        fail = std::move(result.value.fail);
        return Env::Called::Failed;
    }
    value = result.value.number;
    return Env::Called::Value;
}

// The value of the body of the `.param` function `func` (`name`) of the
// level `level` with the arguments `args`, recorded as a node
Val Resolver::call_body(std::size_t level, Sym name, const FuncDef& func,
                        const std::vector<double>& args) {
    const string shown(db_.name(func.name));
    std::vector<Argument> bound;
    string arg_names;
    for (std::size_t i = 0; i < func.args.size(); ++i) {
        bound.push_back({ascii_lower(db_.name(func.args[i])), args[i]});
        if (i > 0) arg_names += ',';
        arg_names += bound.back().name;
    }
    const string body = span_text(db_, func.body);
    calling_.push_back({level, name});
    Evaluated evaluated = eval_text(body, level, bound, Statistical::Allowed, Text::func());
    calling_.pop_back();
    for (const FuncDef* again : index_.func_alters(scopes_[level].def, name)) {
        evaluated.frame.caveats.push_back(
            reasons::func_altered(shown, again->alter, loc_text(db_, again->loc)));
    }
    ChainStep step;
    step.kind = StepKind::ParamFunction;
    step.scope = scopes_[level].path;
    step.name = shown;
    step.text = shown + "(" + arg_names + ") = " + body;
    step.has_value = evaluated.value.ok;
    step.value = evaluated.value.number;
    step.has_loc = true;
    step.loc = loc_of(db_, func.loc);
    const Taint taint = evaluated.frame.taint;
    const std::uint32_t node = graph_.add(std::move(step), std::move(evaluated.frame));
    return {std::move(evaluated.value), node, taint};
}

} // namespace spice::query
