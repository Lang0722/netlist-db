#include "query/params/resolve_element.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "query/dspf/element.h"
#include "query/other_runs.h"
#include "query/params/element_items.h"
#include "query/params/format.h"
#include "query/params/path_m.h"
#include "query/params/reasons.h"
#include "query/params/resolver.h"
#include "query/params/source_t0.h"
#include "query/paths/caveats.h"
#include "query/paths/walk.h"
#include "query/show.h"
#include "text/number_text.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

void add(std::vector<string>& caveats, std::vector<string> more) {
    for (string& caveat : more) caveats.push_back(std::move(caveat));
}

Outcome no_value(string why) { return Outcome::failed(Fail::reason(std::move(why))); }

// --------------------------------------------------------------- one item

// The answer for the element parameter `item` of the element at `path`.
// `level` is the scope of the line; an override of an X line is evaluated
// one level below it.
Resolved resolve_item(Resolver& resolver, const Item& item, std::size_t level, string_view path) {
    const Database& db = resolver.db();
    // the step of the item itself, which starts its chain
    ChainStep step;
    step.kind = StepKind::ElementParam;
    step.scope = string(path);
    step.name = item.name;
    auto written_at = [&](string text, LocIdx loc) {
        step.text = std::move(text);
        step.has_loc = true;
        step.loc = loc_of(db, loc);
    };
    bool has_step = true;

    Evaluated read;
    switch (item.source) {
    case Item::Source::Param: {
        const bool is_override = item.in_new_instance && item.sym != kNoSym;
        read = is_override ? resolver.eval_param(*item.param, level + 1, Statistical::Rejected,
                                                 Text::override_of(item.sym))
                           : resolver.eval_param(*item.param, level, Statistical::Rejected,
                                                 Text::body());
        written_at(param_shown(db, *item.param), item.param->loc);
        break;
    }
    case Item::Source::Word:
        read = resolver.eval_text(item.text, level, {}, Statistical::Rejected, Text::body());
        written_at(item.text, item.loc);
        break;
    case Item::Source::Fail:
        read.value = no_value(item.text);
        has_step = item.param != nullptr;
        if (has_step) written_at(param_shown(db, *item.param), item.param->loc);
        break;
    case Item::Source::Builtin:
        read.value = Outcome::of(item.number);
        step.kind = StepKind::Builtin;
        step.text = item.text;
        break;
    case Item::Source::SourceT0: {
        resolver.open_frame();
        read.value = source_t0(resolver, *item.param, item.td, level);
        read.frame = resolver.close_frame();
        const string_view function = db.name(item.param->name);
        read.frame.caveats.push_back(reasons::source_t0(function));
        step.name = string(function);
        written_at(param_shown(db, *item.param), item.param->loc);
        break;
    }
    }
    step.has_value = read.value.ok;
    step.value = read.value.number;
    for (const string& caveat : item.caveats) read.frame.caveats.push_back(caveat);
    return resolver.answer(item.name, read.value, has_step ? &step : nullptr, read.frame);
}

// The caveat of the override `written` of `name` on the X line that makes
// the level `level`, when another definition wins there: under GLOBAL a
// definition above the new instance beats the override (golden
// `parhier_global`, `nested_global`), so the instance does not use the
// value of the override. The caveats of the value that the instance uses
// follow (a sweep or an `.alter` change of the `.param` that wins).
std::vector<string> shadowed(Resolver& resolver, std::size_t level, Sym name,
                             const ParamDef& written) {
    std::vector<string> caveats;
    const Candidate winner = resolver.find(level, name);
    if (winner.param == nullptr || winner.param == &written) return caveats;
    const Database& db = resolver.db();
    const string& at = resolver.scope(winner.level).path;
    string what;
    switch (winner.kind) {
    case StepKind::GlobalParam: what = "the top-level `.param`"; break;
    case StepKind::LocalParam: what = "the body `.param` of " + ticked(at); break;
    case StepKind::SubcktDefault: what = "the `.subckt` default of " + ticked(at); break;
    default: what = "the `X`-line override of " + ticked(at); break;
    }
    const Val value = resolver.resolve(level, name);
    const string_view shown = db.name(name);
    const string used =
        reasons::shadow_used(shown, value.value.ok, value.value.number, value.value.fail.why);
    caveats.push_back(reasons::override_shadowed(what, shown, param_shown(db, *winner.param),
                                                 loc_text(db, winner.param->loc), used,
                                                 resolver.scope(level).path));
    add(caveats, resolver.node_caveats(value.node));
    return caveats;
}

// `resolve_item`, with the caveat of an override that a definition above
// the new instance beats (see `shadowed`). The text of the override and
// the value that wins can share a caveat (an `.alter` or a sweep of a
// `.param` of the top level): it is given once.
Resolved resolve_with_shadow(Resolver& resolver, const Item& item, std::size_t level,
                             LastLine last, string_view path) {
    std::vector<string> shadow;
    const bool is_override = item.source == Item::Source::Param && item.sym != kNoSym &&
                             last == LastLine::Instance && item.sym != resolver.m();
    if (is_override) shadow = shadowed(resolver, level + 1, item.sym, *item.param);
    Resolved answer = resolve_item(resolver, item, level, path);
    const std::size_t own = answer.caveats.size();
    for (string& caveat : shadow) {
        const auto own_end = answer.caveats.begin() + static_cast<std::ptrdiff_t>(own);
        if (std::find(answer.caveats.begin(), own_end, caveat) == own_end) {
            answer.caveats.push_back(std::move(caveat));
        }
    }
    return answer;
}

// ------------------------------- the passes that depend on the values

// The resolved parameters of an element: `syms[i]` is the name of
// `out[i]`.
struct Values {
    const Database& db;
    ElemKind kind;
    const std::vector<Sym>& syms;
    std::vector<Resolved>& out;

    // The parameter of the built-in name `name`, or null
    Resolved* named(string_view name) const {
        Sym sym = kNoSym;
        if (!db.names.find(name, sym)) return nullptr;
        const auto found = std::find(syms.begin(), syms.end(), sym);
        return found == syms.end() ? nullptr : &out[static_cast<std::size_t>(found - syms.begin())];
    }
    // The name of the value of an R, C or L line, or null
    const char* value_name() const {
        switch (kind) {
        case ElemKind::Resistor: return "r";
        case ElemKind::Capacitor: return "c";
        case ElemKind::Inductor: return "l";
        default: return nullptr;
        }
    }
    // The value of an R, C or L line, or null
    Resolved* rcl_value() const {
        const char* name = value_name();
        return name == nullptr ? nullptr : named(name);
    }
    // Whether the element has a multiplier and geometric parameters: a
    // device that the parser reads
    bool is_device() const {
        return kind != ElemKind::Vsource && kind != ElemKind::Isource &&
               kind != ElemKind::Instance && kind != ElemKind::Other;
    }
};

// The value of an R, C or L line with the `scale=` of the line, which
// multiplies it: `res eff`, `cap eff`, `ind eff` of `.option list` and the
// `.op` values (golden `src_delay_scale`, `elem_scale_cl`). The chain of
// the scale follows the one of the value.
void apply_line_scale(const Values& values) {
    Resolved* value = values.rcl_value();
    const Resolved* scale = values.named("scale");
    if (value == nullptr || scale == nullptr || !value->has_value) return;
    if (!scale->has_value) {
        value->has_value = false;
        value->unresolved = "HSPICE multiplies the value by the line's `scale=`, which has no "
                            "value: " +
                            scale->unresolved;
        return;
    }
    if (scale->value == 1.0) return;
    const double written = value->value;
    value->value = written * scale->value;
    value->caveats.push_back("the line's `scale=" + plain_text(scale->value) +
                             "` multiplies the value as written (" + short_number(written) +
                             "): HSPICE's effective value is " + short_number(value->value) +
                             " (golden `src_delay_scale`, `elem_scale_cl`)");
    const std::vector<ChainStep> of_scale = scale->chain;
    value->chain.insert(value->chain.end(), of_scale.begin(), of_scale.end());
}

// A coefficient or `dtemp=` of an R, C or L line: 0 when the line has
// none
struct Coefficient {
    bool has_value = true;
    double value = 0;

    explicit Coefficient(const Resolved* written) {
        if (written == nullptr) return;
        has_value = written->has_value;
        value = written->value;
    }
};

// The caveat on the value of an R, C or L line with TC1 or TC2 at a
// temperature other than TNOM: the value that `.op` uses at that
// temperature, and the runs and sweeps that change the temperature.
void tc_caveats(Resolver& resolver, const Values& values) {
    Resolved* value = values.rcl_value();
    if (value == nullptr) return;
    const Database& db = values.db;
    const Resolved* tc1 = values.named("tc1");
    const Resolved* tc2 = values.named("tc2");
    const Resolved* dtemp = values.named("dtemp");
    auto is_set = [](const Resolved* tc) {
        return tc != nullptr && !(tc->has_value && tc->value == 0.0);
    };
    if (!is_set(tc1) && !is_set(tc2)) return;

    std::vector<string> caveats;
    const Outcome temperature = resolver.temperature().value;
    const double tnom = resolver.tnom();
    // `dtemp=` on the line: the element is that much warmer
    const Coefficient warmer(dtemp);
    const bool at_tnom = warmer.has_value && temperature.number + warmer.value == tnom;
    if (temperature.ok && !at_tnom) {
        string shown;
        if (dtemp != nullptr) {
            shown = warmer.has_value ? " + DTEMP " + plain_text(warmer.value)
                                     : " + DTEMP (not resolved)";
        }
        const Coefficient a(tc1), b(tc2);
        string adjusted;
        if (value->has_value && a.has_value && b.has_value && warmer.has_value) {
            const double dt = temperature.number + warmer.value - tnom;
            adjusted =
                " = " + short_number(value->value * (1.0 + a.value * dt + b.value * dt * dt));
        }
        caveats.push_back("TC1/TC2 are set and the temperature is " +
                          plain_text(temperature.number) + shown + " (TNOM " + plain_text(tnom) +
                          "): HSPICE's `.op` uses " + values.value_name() +
                          "*(1 + TC1*dT + TC2*dT^2)" + adjusted +
                          " at that temperature; this value is the one at TNOM (golden "
                          "`res_tc_positional`, `cl_tc_positional`, `rcl_param_tc`; TNOM from "
                          "`.option tnom`, `dtemp=` and `scale=`: golden `tc_tnom_dtemp`)");
        add(caveats, temp_alter_caveats(db));
        add(caveats, option_alter_caveats(db, "tnom"));
    }
    // a sweep of the temperature changes the value, also from TNOM
    for (const char* swept : {"temp", "temper"}) {
        Sym sym = kNoSym;
        if (db.names.find(swept, sym)) add(caveats, swept_caveats(db, sym));
    }
    add(value->caveats, std::move(caveats));
}

// The caveat on an `m` of zero or less of a device or an X line
void m_caveat(const Values& values) {
    if (!values.is_device() && values.kind != ElemKind::Instance) return;
    Resolved* m = values.named("m");
    if (m == nullptr || !m->has_value || m->value > 0.0) return;
    m->caveats.push_back("HSPICE rejects a multiplier of zero or less on an instance path "
                         "(golden `elem_m_zero`, `hier_m_zero`, `m_expr_zero`; diagnostic "
                         "`m_not_positive`)");
}

// The caveat of each geometric parameter of a device when `.option scale`
// is set: HSPICE multiplies it, and the value here is as written.
void option_scale_caveats(const Values& values) {
    static constexpr string_view kGeometric[] = {"w", "l", "ad", "as", "pd", "ps", "area", "pj"};
    const Database& db = values.db;
    Sym scale = kNoSym;
    if (!values.is_device() || !db.names.find("scale", scale)) return;
    const ParamDef* option = nullptr; // the last one of the first run
    for (const ParamDef& p : db.options) {
        if (p.name == scale && p.alter == 0) option = &p;
    }
    if (option == nullptr || (option->has_num && option->num == 1.0)) return;
    for (string_view name : kGeometric) {
        // the `l` of an inductor is its inductance, not a length
        if (values.kind == ElemKind::Inductor && name == "l") continue;
        Resolved* geometric = values.named(name);
        if (geometric == nullptr) continue;
        geometric->caveats.push_back("`.option scale` is set (" + loc_text(db, option->loc) +
                                     "): HSPICE multiplies this geometric parameter by it; the "
                                     "value here is as written");
        add(geometric->caveats, option_alter_caveats(db, "scale"));
    }
}

// -------------------------------------------------------------- the query

// The caveats of the element `e` at the end of the walked path `walked`,
// before those of its parameters
std::vector<string> element_caveats(const Database& db, const Walk& walked, const Element& e) {
    std::vector<string> caveats = walked.caveats;
    if (e.kind == ElemKind::Other) {
        caveats.push_back("element type not parsed: its node list and its parameters are not "
                          "trusted");
    } else if (e.kind == ElemKind::Instance && walked.binding() == kNoDef) {
        const string_view callee = e.callee != kNoSym ? db.name(e.callee) : "";
        caveats.push_back("no definition of subckt " + ticked(callee) +
                          " is visible on this path (diagnostic `unresolved_subckt`)");
    }
    add(caveats, path_caveats(db, walked));
    add(caveats, param_alter_caveats(db, walked));
    return caveats;
}

bool resolve_element_here(const Database& db, string_view path, ElementParams& answer,
                          QueryError& error) {
    Walk walked;
    if (!dspf::walk_element(db, path, walked, error)) return false;
    const ElemAt at = walked.element();
    if (!at.is_set()) {
        return bad_argument(error, "the path is empty: it names the root, not an element");
    }
    const Element& e = db.element(at);
    answer = ElementParams{};
    answer.kind = string(kind_name(e.kind, e.letter));
    answer.caveats = element_caveats(db, walked, e);

    // the overrides of an X line are evaluated in the scope of the
    // instance that it makes, one level below the line
    const LastLine last = e.kind == ElemKind::Instance && walked.binding() != kNoDef
                              ? LastLine::Instance
                              : LastLine::Holder;
    Resolver resolver(db, path_scopes(db, walked, last));
    const std::size_t level = resolver.last_level() - (last == LastLine::Instance ? 1 : 0);
    add(answer.caveats, path_m_caveats(resolver, level));
    ElementItems read = element_items(db, at, last);
    add(answer.caveats, std::move(read.caveats));
    if (read.model != kNoSym) answer.model = string(db.name(read.model));

    std::vector<Sym> syms;
    for (const Item& item : read.items) {
        syms.push_back(item.sym);
        answer.params.push_back(resolve_with_shadow(resolver, item, level, last, walked.path));
    }
    const Values values{db, e.kind, syms, answer.params};
    apply_line_scale(values);
    tc_caveats(resolver, values);
    m_caveat(values);
    option_scale_caveats(values);
    // `.dc v1 0 1 0.1`: the DC value of a source of the top level is swept
    const bool is_source = e.kind == ElemKind::Vsource || e.kind == ElemKind::Isource;
    if (is_source && at.holder == kRoot) {
        for (Resolved& param : answer.params) {
            if (param.name != "dc") continue;
            add(param.caveats, swept_caveats(db, e.name));
            break;
        }
    }
    for (Resolved& param : answer.params) {
        // `1e300 scale=1e10`, a PWL of huge values
        if (param.has_value && !std::isfinite(param.value)) {
            param.has_value = false;
            param.unresolved = reasons::kOutOfRange;
        }
    }
    answer.path = std::move(walked.path);
    return true;
}

} // namespace

bool resolve_element(const Database& db, std::string_view path, ElementParams& answer,
                     QueryError& error) {
    return query_on_big_stack([&] { return resolve_element_here(db, path, answer, error); },
                              error);
}

} // namespace spice::query
