// The temperature of the circuit (`temper`), as the resolver reads it:
// the first `.temp` value of the first run, else the last `.option tnom`
// number, else 25.
#include "query/other_runs.h"
#include "query/params/reasons.h"
#include "query/params/resolver.h"
#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

// Whether the `.temp` line of `temp` has more text after its first value
// (a list of temperatures)
bool more_on_line(const Database& db, const ParamDef& temp) {
    if (!temp.has_text) return false;
    string_view rest = string_view(db.files[temp.text.file].text).substr(temp.text.end);
    string_view line = rest.substr(0, rest.find('\n'));
    line = trim_start(trim_end(line.substr(0, line.find('$'))));
    while (starts_with(line, '\'')) line.remove_prefix(1);
    line = trim_start(line);
    // a comma at the end gives no second value (deck `t_comma_end`)
    while (starts_with(line, ',')) line.remove_prefix(1);
    return !trim_start(line).empty();
}

// The step of `temper` in a chain: its text, and its line when it has one
ChainStep temper_step(const Database& db, string text, const ParamDef* line) {
    ChainStep step;
    step.kind = StepKind::Builtin;
    step.name = "temper";
    step.text = std::move(text);
    step.has_loc = line != nullptr;
    if (line != nullptr) step.loc = loc_of(db, line->loc);
    return step;
}

} // namespace

Val Resolver::temperature() {
    if (has_temperature_) return temperature_.memoized();
    // a `.temp` value that uses `temper` gets this
    has_temperature_ = true;
    temperature_ = Val::plain(Outcome::failed(Fail::reason(reasons::kTempUsesTemper)));

    std::vector<const ParamDef*> temps; // of the first run
    for (const ParamDef& temp : db_.temps) {
        if (temp.alter == 0) temps.push_back(&temp);
    }
    // a `.temp` line of an `.alter` block sets the temperature of the
    // later runs; a `.dc temp` sweeps it
    std::vector<string> changed = temp_alter_caveats(db_);
    for (string_view name : {"temp", "temper"}) {
        Sym sym;
        if (!db_.names.find(name, sym)) continue;
        for (string& caveat : swept_caveats(db_, sym)) changed.push_back(std::move(caveat));
    }

    Outcome value;
    ChainStep step;
    Frame frame;
    if (!temps.empty()) {
        const ParamDef& first = *temps[0];
        Evaluated evaluated = eval_param(first, 0, Statistical::Allowed, Text::body());
        value = std::move(evaluated.value);
        frame = std::move(evaluated.frame);
        if (temps.size() > 1 || more_on_line(db_, first)) {
            frame.caveats.push_back(reasons::more_temperatures(loc_text(db_, first.loc)));
        }
        step = temper_step(db_, param_shown(db_, first), &first);
    } else if (const ParamDef* tnom = tnom_option()) {
        // As measured, with no `.temp` HSPICE runs at TNOM: `.option
        // tnom=27` gives temp=27 (decks `t_tnom_op`, `p_option_tnom`)
        value = Outcome::of(tnom->num);
        step = temper_step(db_, param_shown(db_, *tnom), tnom);
    } else {
        value = Outcome::of(25.0);
        step = temper_step(db_, reasons::kTemperDefaultStep, nullptr);
    }
    for (string& caveat : changed) frame.caveats.push_back(std::move(caveat));
    step.has_value = value.ok;
    step.value = value.number;

    const Taint taint = frame.taint;
    const std::uint32_t node = graph_.add(std::move(step), std::move(frame));
    Val temperature{std::move(value), node, taint};
    temperature_ = temperature.memoized();
    return temperature;
}

} // namespace spice::query
