// The answer `resolve_element`: the values of each kind of element line,
// then what the values of the line together say (the `scale=` of an R, C or
// L line, its temperature coefficients, `m`, `.option scale`, a sweep).
#include "query/resolve_element.h"

#include <cmath>
#include <optional>

#include "dspf/files.h"
#include "elab/rcl_line.h"
#include "query/element.h"
#include "query/other_runs.h"
#include "query/paths.h"
#include "query/reasons.h"
#include "query/show.h"
#include "query/values.h"
#include "spice/levels.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

bool is_rcl(RecordKind kind) {
    return kind == RecordKind::Resistor || kind == RecordKind::Capacitor ||
           kind == RecordKind::Inductor;
}

// R, C, L, M, Q, D: the lines with `m` and sizes
bool is_device(RecordKind kind) {
    return is_rcl(kind) || kind == RecordKind::Mosfet || kind == RecordKind::Bjt ||
           kind == RecordKind::Diode;
}

class Items {
  public:
    Items(const Values& values, const PathElement& element, ElementParams& answer)
        : values_(values), element_(element), line_(*element.line), answer_(answer),
          level_(element.level) {}

    void read(Readers& readers);

  private:
    ChainStep step(string_view name, Span text) const;
    Resolved value(const ElementValue& value, std::size_t level) const;
    void rcl(Readers& readers);
    std::string word_reading(Readers& readers) const;
    void source();
    void x_line();
    Resolved* named(string_view name);
    const char* value_name() const;
    void line_scale();
    void tc_caveats();
    void m_caveat();
    void option_scale(const Readers& readers);

    const Values& values_;
    const PathElement& element_;
    const ElementLine& line_;
    ElementParams& answer_;
    std::size_t level_;
};

// The value itself, first in its chain
ChainStep Items::step(string_view name, Span text) const {
    ChainStep out;
    out.kind = StepKind::ElementParam;
    out.scope = values_.found().path;
    out.name = string(name);
    out.text = written(*line_.file, text);
    out.has_loc = text.is_set();
    if (out.has_loc) out.loc = values_.session().loc(line_.file, text.line);
    return out;
}

Resolved Items::value(const ElementValue& value, std::size_t level) const {
    return values_.value(level, value.value, Origin::Kind::Element, step(value.name, value.text));
}

void Items::read(Readers& readers) {
    switch (line_.kind()) {
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor: rcl(readers); break;
    case RecordKind::VoltageSource:
    case RecordKind::CurrentSource: source(); break;
    case RecordKind::SubcktCall: x_line(); break;
    case RecordKind::OtherElement:
        for (const ElementValue& v : element_.values.values) {
            const ChainStep own = step(v.name, v.text);
            answer_.params.push_back(Values::failed(
                string(v.name), "element type not parsed: its parameters are not resolved", &own));
        }
        break;
    default:
        for (const ElementValue& v : element_.values.values) {
            answer_.params.push_back(value(v, level_));
        }
        break;
    }
    line_scale();
    tc_caveats();
    m_caveat();
    option_scale(readers);
    // `.dc v1 0 1 0.1`: the DC value of a source of the top level is swept
    const bool source = line_.kind() == RecordKind::VoltageSource ||
                        line_.kind() == RecordKind::CurrentSource;
    Resolved* dc = named("dc");
    if (source && element_.holder == nullptr && dc != nullptr) {
        append(dc->caveats, swept_caveats(values_.session(), line_.name()));
    }
    for (Resolved& param : answer_.params) {
        if (param.has_value && !std::isfinite(param.value)) {
            param.has_value = false;
            param.unresolved =
                "the value is out of the range of a 64-bit float (an overflow): not resolved";
        }
    }
}

string card_place(const Session& session, const Item<Model>& card) {
    return "`.model` at " + loc_text(session, card.file, card->name.line);
}

void Items::rcl(Readers& readers) {
    const Session& session = values_.session();
    const string_view model = element_.values.model;
    LineCard card;
    if (!model.empty()) card = readers.cards.line_card(element_.path, line_.kind(), model);
    const bool has_card = card.status == LineCard::Status::Found;
    if (!model.empty() && !has_card) {
        answer_.caveats.push_back("no `.model " + string(model) +
                                  "` card is visible from the line");
    }
    bool has_value = false;
    for (const ElementValue& v : element_.values.values) {
        Resolved item = value(v, level_);
        const bool is_value = v.form == ElementValue::Form::Place && v.name == value_name();
        if (is_value && has_card) {
            string caveat = "the element has the model " + ticked(model) + " (" +
                            card_place(session, *card.card) +
                            "): some parameters of the card (a scale, a TC) can change the "
                            "effective value, and this value does not use them (resolve_model "
                            "gives the card's parameters)" +
                            model_alter_note(session, model);
            item.caveats.insert(item.caveats.begin(), std::move(caveat));
        }
        if (is_value) {
            string reading = word_reading(readers);
            if (!reading.empty()) item.caveats.insert(item.caveats.begin(), std::move(reading));
        }
        has_value = has_value || is_value;
        answer_.params.push_back(std::move(item));
    }
    if (has_value) return;
    if (element_.values.unread_value.is_set()) {
        const ChainStep own = step(value_name(), element_.values.unread_value);
        answer_.params.insert(answer_.params.begin(),
                              Values::failed(value_name(), unread_value(element_), &own));
        return;
    }
    string why = value_of_card(readers, session, element_);
    if (why.empty()) why = "the line has no value";
    ChainStep own = step(value_name(), Span::none());
    own.text = string(model);
    own.has_loc = true;
    own.loc = session.loc(line_.file, line_.name_span().line);
    answer_.params.insert(answer_.params.begin(),
                          Values::failed(value_name(), why, model.empty() ? nullptr : &own));
}

// A word that can name a model or a parameter: `rval`, `nch.1`
bool is_name_word(string_view word) {
    if (word.empty() || is_ascii_digit(word.front())) return false;
    for (char c : word) {
        const char lower = ascii_lower(c);
        const bool name_char = (lower >= 'a' && lower <= 'z') || is_ascii_digit(c) || c == '_' ||
                               c == '.' || c == ':' || static_cast<unsigned char>(c) >= 0x80;
        if (!name_char) return false;
    }
    return true;
}

// How the words of an R, C or L line give its value, when a name or a
// quoted expression is in the place of the value (elab/rcl_line.h)
string Items::word_reading(Readers& readers) const {
    auto is_card = [&](string_view name) {
        return readers.cards.line_card(element_.path, line_.kind(), name).status ==
               LineCard::Status::Found;
    };
    const RclReading reading = read_rcl_line(line_, is_card);
    if (!reading.value.is_set() || reading.model_after_value) return string();
    const Span text = reading.value.text();
    const SourceFile& file = *line_.file;
    // The key of the letter (`r=5k`): the parser keeps its value when the
    // line also has words (Passive::word_and_key)
    const Passive& passive = line_.passive();
    const string letter = value_name();
    const Value* key = passive.word_and_key ? &passive.value : nullptr;
    if (key != nullptr && key->text().start == text.start) return string();
    const string word = written(file, text);
    const bool quoted =
        text.start > 0 && (file.text[text.start - 1] == '\'' || file.text[text.start - 1] == '"');
    const string keyed =
        key == nullptr ? string() : "`" + letter + "=" + written(file, key->text()) + "`";
    // After the value and the key: the TCs by place, a word with no place,
    // and the letters probed
    string after;
    if (reading.tcs > 0) {
        after += quoted ? ". The numbers after it are TC1 and TC2, as after a name (golden "
                          "`rcl_tc_kw_after`; not probed after a quoted expression)"
                        : ". The numbers after the name are TC1 and TC2 (golden "
                          "`rcl_tc_kw_after`)";
    }
    if (reading.unplaced.is_set()) {
        after += ". The third number after the value (" +
                 ticked(written(file, reading.unplaced)) + ") has no place and is not used";
    }
    if (line_.kind() != RecordKind::Resistor && !quoted) {
        after += ". A name before the `" + letter + "=` was probed for R only";
    }
    if (quoted) {
        if (key == nullptr) return string();
        string model;
        if (!reading.model.empty() && reading.model.data() < file.text.data() + text.start) {
            model = ". " + ticked(reading.model) +
                    " before it is the model, as in `R1 1 0 rmod 2k` (golden `res_model`); a "
                    "quoted value after a model name, then the `" + letter + "=`, was not probed";
        } else if (!reading.model.empty()) {
            model = ". " + ticked(reading.model) +
                    " after it is the model, as in `L1 1 2 1n lmod` (golden `ind_value_model`); "
                    "with a quoted value this was not probed";
        }
        return "the quoted expression `'" + word +
               "'` in the place of the value is the value: HSPICE uses it and not the " + keyed +
               " after it, on R, C and L lines (golden `rcl_quoted_sticky_local`, "
               "`rcl_quoted_more`); a number there gives the " +
               keyed + " value (golden `elem_dup_kw`)" + after + model;
    }
    if (!is_name_word(word)) return string();
    const string first =
        ticked(word) + " names no visible `.model` card, so it is read as the value";
    if (key != nullptr) {
        return first + ": HSPICE uses it and not the " + keyed +
               " after it (golden `rcl_kw_after_more`: `r6 6 0 rval r=5k` gives 2k; a number "
               "before `" + letter + "=` gives the `" + letter + "=` value, golden `elem_dup_kw`)" +
               after;
    }
    const bool model_after = !reading.model.empty() &&
                             reading.model.data() > file.text.data() + text.start;
    if (model_after) {
        return first + " and " + ticked(reading.model) +
               " as the model, as in `L1 1 2 1n lmod` (golden `ind_value_model`; with a "
               "parameter name as the value, golden `ind_name_model`)";
    }
    if (reading.tcs == 0) return string();
    string unplaced;
    if (reading.unplaced.is_set()) {
        unplaced = ". The third number after the value (" +
                   ticked(written(file, reading.unplaced)) + ") has no place and is not used";
    }
    return first + " and " + ticked(written(file, reading.tc[0].text())) +
           " as TC1, as in `R1 1 0 1k 0.004` (golden `res_tc_positional`, `cl_tc_positional`; "
           "with a parameter name as the value, golden `rcl_param_tc`, `rcl_name_first_cl`)" +
           unplaced;
}

void Items::source() {
    const ElementValues& written = element_.values;
    const string function =
        written.function.is_set() ? string(line_.text(written.function)) : string();
    bool has_dc = false;
    bool has_phase = false;
    for (const ElementValue& v : written.values) {
        has_dc = has_dc || (v.form == ElementValue::Form::Place && v.name == "dc");
        has_phase = has_phase || (v.form == ElementValue::Form::Place && v.name == "acphase");
    }
    for (const ElementValue& v : written.values) {
        if (v.form == ElementValue::Form::Place && v.name == "dc") {
            answer_.params.push_back(value(v, level_));
        }
    }
    if (!has_dc && !function.empty()) {
        answer_.params.push_back(
            values_.at_t0(level_, line_, step(function, written.function_text)));
    } else if (!has_dc) {
        Resolved zero;
        zero.name = "dc";
        zero.has_value = true;
        ChainStep builtin;
        builtin.scope = values_.found().path;
        builtin.text = "0 (no DC value on the line)";
        builtin.name = "dc";
        builtin.has_value = true;
        zero.chain.push_back(builtin);
        zero.caveats.push_back("the line has no DC value and no function: its DC value is 0, as "
                               "in SPICE (not probed)");
        answer_.params.push_back(std::move(zero));
    }
    if (!function.empty()) {
        const ChainStep own = step(function, written.function_text);
        const string why =
            "a " + function + " waveform has no single value: " +
            (has_dc ? "`.op` uses the DC value of the line (golden `src_forms`)"
                    : "with no DC value on the line, `dc` is its value at t=0");
        answer_.params.push_back(Values::failed(function, why, &own));
    }
    for (const ElementValue& v : written.values) {
        const bool place = v.form == ElementValue::Form::Place;
        if ((place && v.name == "dc") || v.form == ElementValue::Form::Argument) continue;
        answer_.params.push_back(value(v, level_));
        if (place && v.name == "ac" && !has_phase) {
            // golden `src_ac_default_phase`
            Resolved phase;
            phase.name = "acphase";
            phase.has_value = true;
            ChainStep builtin;
            builtin.scope = values_.found().path;
            builtin.name = "acphase";
            builtin.text = "0 (no AC phase on the line: the default)";
            builtin.has_value = true;
            phase.chain.push_back(builtin);
            answer_.params.push_back(std::move(phase));
        }
    }
}

// Under GLOBAL, a definition above the new instance beats its override
// (golden `parhier_global`, `nested_global`)
string shadowed(const Resolved& used, string_view name, const string& instance) {
    const ChainStep& winner = used.chain.front();
    string what;
    switch (winner.kind) {
    case StepKind::GlobalParam: what = "the top-level `.param`"; break;
    case StepKind::LocalParam: what = "the body `.param` of " + ticked(winner.scope); break;
    case StepKind::SubcktDefault: what = "the `.subckt` default of " + ticked(winner.scope); break;
    default: what = "the `X`-line override of " + ticked(winner.scope); break;
    }
    const string at = winner.has_loc ? winner.loc.file + ":" + std::to_string(winner.loc.line)
                                     : string();
    const string uses = used.has_value
                            ? "the instance uses " + string(name) + " = " + short_number(used.value)
                            : "the instance's " + ticked(name) + " has no value (" +
                                  used.unresolved + ")";
    return "HSPICE does not use this override: under parhier=global " + what + " `" +
           winner.name + "=" + winner.text + "` at " + at + " wins over it, so " + uses +
           " (golden `parhier_global`, `nested_global`; resolve_param on " + ticked(instance) +
           " gives the chain)";
}

// An override is evaluated in the new instance (the overridden name itself
// above it); `m` and a number in the scope of the line (golden
// `ovr_scope_more_local`).
void Items::x_line() {
    const FoundPath& found = values_.found();
    for (const ElementValue& v : element_.values.values) {
        const bool m = equals_ignore_case(v.name, "m");
        const ChainStep own = step(v.name, v.text);
        if (!found.makes_instance && !m && !v.value.is_number) {
            answer_.params.push_back(Values::failed(
                string(v.name),
                "the subckt that the line calls has no visible definition on this path, or the "
                "line makes no instance, and HSPICE evaluates an override in the scope of the "
                "new instance: not resolved",
                &own));
            continue;
        }
        if (m || !found.makes_instance) {
            answer_.params.push_back(value(v, level_));
            continue;
        }
        Origin winner;
        Resolved used = values_.param(level_ + 1, v.name, &winner);
        const bool own_value = winner.kind == Origin::Kind::Override &&
                               winner.file == line_.file && winner.value.start == v.text.start;
        if (own_value && !used.chain.empty()) {
            ChainStep& first = used.chain.front();
            first.kind = StepKind::ElementParam;
            first.name = own.name;
            used.name = own.name;
            answer_.params.push_back(std::move(used));
            continue;
        }
        Resolved item = v.value.is_number ? value(v, level_)
                                          : values_.value(level_ + 1, v.value,
                                                          Origin::Kind::Override, own);
        if (!used.chain.empty()) {
            item.caveats.push_back(shadowed(used, v.name, values_.scope(level_ + 1)));
            for (const string& caveat : used.caveats) {
                if (std::find(item.caveats.begin(), item.caveats.end(), caveat) ==
                    item.caveats.end()) {
                    item.caveats.push_back(caveat);
                }
            }
        }
        answer_.params.push_back(std::move(item));
    }
}

Resolved* Items::named(string_view name) {
    for (Resolved& param : answer_.params) {
        if (equals_ignore_case(param.name, name)) return &param;
    }
    return nullptr;
}

const char* Items::value_name() const {
    switch (line_.kind()) {
    case RecordKind::Resistor: return "r";
    case RecordKind::Capacitor: return "c";
    default: return "l";
    }
}

// The `scale=` of an R, C or L line multiplies its value (golden
// `src_delay_scale`, `elem_scale_cl`); its chain follows the value's.
void Items::line_scale() {
    if (!is_rcl(line_.kind())) return;
    Resolved* value = named(value_name());
    const Resolved* scale = named("scale");
    if (value == nullptr || scale == nullptr || !value->has_value) return;
    if (!scale->has_value) {
        value->has_value = false;
        value->unresolved = "HSPICE multiplies the value by the line's `scale=`, which has no "
                            "value: " +
                            scale->unresolved;
        return;
    }
    if (scale->value == 1.0) return;
    const double as_written = value->value;
    value->value = as_written * scale->value;
    value->caveats.push_back("the line's `scale=" + plain_text(scale->value) +
                             "` multiplies the value as written (" + short_number(as_written) +
                             "): HSPICE's effective value is " + short_number(value->value) +
                             " (golden `src_delay_scale`, `elem_scale_cl`)");
    const std::vector<ChainStep> of_scale = scale->chain;
    value->chain.insert(value->chain.end(), of_scale.begin(), of_scale.end());
}

// A coefficient or `dtemp=`: 0 when the line has none, none when it has no value
std::optional<double> coefficient(const Resolved* written) {
    if (written == nullptr) return 0.0;
    if (!written->has_value) return std::nullopt;
    return written->value;
}

// `.option tnom` of the first run: the last plain number, else 25
double tnom_of(const Session& session) {
    double tnom = 25.0;
    const TopLevel& top = session.top();
    for (const Item<Option>* option :
         in_order(session.netlist().top, top.active.branches, &Level::options,
                  &BlockPlace::options)) {
        const Value& value = (*option)->value;
        if (equals_ignore_case(option->text((*option)->name), "tnom") && value.is_number()) {
            tnom = value.as_number();
        }
    }
    return tnom;
}

// TC1 or TC2 at a temperature other than TNOM: the value `.op` uses there,
// and the runs and sweeps that change the temperature
void Items::tc_caveats() {
    if (!is_rcl(line_.kind())) return;
    Resolved* value = named(value_name());
    if (value == nullptr) return;
    const Session& session = values_.session();
    const Resolved* tc1 = named("tc1");
    const Resolved* tc2 = named("tc2");
    const Resolved* dtemp = named("dtemp");
    auto is_set = [](const Resolved* tc) {
        return tc != nullptr && !(tc->has_value && tc->value == 0.0);
    };
    if (!is_set(tc1) && !is_set(tc2)) return;
    std::vector<string> caveats;
    const EvalResult temperature = session.top().scope.get("temper");
    const double tnom = tnom_of(session);
    const std::optional<double> warmer = coefficient(dtemp);
    const bool at_tnom = warmer && temperature.ok && temperature.value + *warmer == tnom;
    if (temperature.ok && !at_tnom) {
        string shown;
        if (dtemp != nullptr) {
            shown = warmer ? " + DTEMP " + plain_text(*warmer) : " + DTEMP (not resolved)";
        }
        const std::optional<double> a = coefficient(tc1);
        const std::optional<double> b = coefficient(tc2);
        string adjusted;
        if (value->has_value && a && b && warmer) {
            const double dt = temperature.value + *warmer - tnom;
            adjusted = " = " + short_number(value->value * (1.0 + *a * dt + *b * dt * dt));
        }
        caveats.push_back("TC1/TC2 are set and the temperature is " +
                          plain_text(temperature.value) + shown + " (TNOM " + plain_text(tnom) +
                          "): HSPICE's `.op` uses " + value_name() +
                          "*(1 + TC1*dT + TC2*dT^2)" + adjusted +
                          " at that temperature; this value is the one at TNOM (golden "
                          "`res_tc_positional`, `cl_tc_positional`, `rcl_param_tc`; TNOM from "
                          "`.option tnom`, `dtemp=` and `scale=`: golden `tc_tnom_dtemp`)");
        append(caveats, temp_alter_caveats(session));
        append(caveats, option_alter_caveats(session, "tnom"));
    }
    // A sweep of the temperature changes the value, also from TNOM
    append(caveats, swept_caveats(session, "temp"));
    append(caveats, swept_caveats(session, "temper"));
    append(value->caveats, std::move(caveats));
}

void Items::m_caveat() {
    if (!is_device(line_.kind()) && line_.kind() != RecordKind::SubcktCall) return;
    Resolved* m = named("m");
    if (m == nullptr || !m->has_value || m->value > 0.0) return;
    m->caveats.push_back("HSPICE rejects a multiplier of zero or less on an instance path "
                         "(golden `elem_m_zero`, `hier_m_zero`, `m_expr_zero`; diagnostic "
                         "`m_not_positive`)");
}

// `.option scale` multiplies the sizes of a device (models/options.h)
void Items::option_scale(const Readers& readers) {
    static constexpr string_view kGeometric[] = {"w", "l", "ad", "as", "pd", "ps", "area", "pj"};
    if (!is_device(line_.kind()) || readers.models.options().scale == 1.0) return;
    const Session& session = values_.session();
    const Item<Option>* option = nullptr; // the last one that sets it
    for (const Item<Option>* item :
         in_order(session.netlist().top, session.top().active.branches, &Level::options,
                  &BlockPlace::options)) {
        if (equals_ignore_case(item->text((*item)->name), "scale") && (*item)->value.is_number()) {
            option = item;
        }
    }
    if (option == nullptr) return;
    for (string_view name : kGeometric) {
        // the `l` of an inductor is its inductance, not a length
        if (line_.kind() == RecordKind::Inductor && name == "l") continue;
        Resolved* geometric = named(name);
        if (geometric == nullptr) continue;
        geometric->caveats.push_back("`.option scale` is set (" +
                                     loc_text(session, option->file, (*option)->name.line) +
                                     "): HSPICE multiplies this geometric parameter by it; the "
                                     "value here is as written");
        append(geometric->caveats, option_alter_caveats(session, "scale"));
    }
}

bool parasitic_params(Readers& readers, const FoundPath& found, string_view asked,
                      ElementParams& answer, QueryError& error) {
    const dspf::IncludedDspf& dspf = *found.flat.dspf;
    const dspf::ParasiticLine& line = *found.parasitic;
    string statement;
    dspf::ReadError failed;
    if (!dspf::read_statement(dspf.file(), line, statement, failed)) {
        return dspf_unread(error, dspf.path(), failed);
    }
    // the value on its first line, as the load reads it
    dspf::RcWords words;
    Resolved value;
    value.has_value = dspf::read_rc_words(string_view(statement).substr(0, statement.find('\n')),
                                          words) &&
                      dspf::rc_value(words, line.letter, value.value);
    const bool resistor = line.letter == dspf::RcLetter::R;
    answer = ElementParams{};
    answer.path = ascii_lower(trim(asked));
    answer.kind = resistor ? "resistor" : "capacitor";
    answer.caveats = line_caveats(found, readers);
    value.name = resistor ? "r" : "c";
    if (!value.has_value) {
        value.unresolved = "the value of the parasitic line is not one number: not resolved";
    }
    ChainStep own;
    own.kind = StepKind::ElementParam;
    own.scope = answer.path;
    own.name = value.name;
    own.text = value.has_value ? plain_text(value.value) : string();
    own.has_value = value.has_value;
    own.value = value.value;
    own.has_loc = true;
    own.loc = Loc{dspf.path(), line.line};
    value.chain.push_back(own);
    answer.params.push_back(std::move(value));
    return true;
}

} // namespace

bool resolve_element(const Session& session, string_view path, ElementParams& answer,
                     QueryError& error) {
    return session.with_readers([&](Readers& readers) {
        FoundPath found;
        if (!find_path(session, readers, path, PathWant::Element, found, error)) {
            return false;
        }
        if (found.parasitic != nullptr) {
            return parasitic_params(readers, found, path, answer, error);
        }
        if (found.element == nullptr) {
            return bad_argument(error, "the path is empty: it names the root, not an element");
        }
        PathElement element;
        read_element(readers, found, element);
        const ElementLine& line = *element.line;
        const Values values(session, found);
        answer = ElementParams{};
        answer.path = found.path;
        answer.kind = kind_name(line.kind(), line.name());
        answer.model = string(element.values.model);
        answer.caveats = reading_caveats(found, path);
        append(answer.caveats, element_problems(found, false));
        append(answer.caveats, line_caveats(found, readers));
        append(answer.caveats, parhier_alter_caveats(session));
        append(answer.caveats, path_alter_caveats(session, found));
        append(answer.caveats, values.multiplier_caveats(element.level));
        Items(values, element, answer).read(readers);
        return true;
    });
}

} // namespace spice::query
