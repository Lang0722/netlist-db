#include "query/params/source_t0.h"

#include <cmath>
#include <string>
#include <string_view>
#include <vector>

#include "query/show.h"
#include "query/text.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

using Words = std::vector<string_view>;

Outcome no_value(string why) { return Outcome::failed(Fail::reason(std::move(why))); }

// The value of the word `index` of `words`, a word of a source function,
// at the level `level`
Outcome word(Resolver& resolver, const Words& words, std::size_t index, std::size_t level) {
    if (index >= words.size()) return no_value("the function has too few arguments");
    return resolver.eval_word(words[index], level);
}

// offset + amplitude * sin(phase): the formula of SIN at t=0, also before
// its delay (golden `src_sin_t0`)
Outcome sin_t0(Resolver& resolver, const Words& words, std::size_t level) {
    constexpr double kRadiansOfDegree = 3.14159265358979323846 / 180.0;
    const Outcome offset = word(resolver, words, 0, level);
    if (!offset.ok || words.size() <= 5) return offset;
    const Outcome phase = word(resolver, words, 5, level);
    if (!phase.ok) return phase;
    if (phase.number == 0.0) return offset;
    const Outcome amplitude = word(resolver, words, 1, level);
    if (!amplitude.ok) return amplitude;
    const double at_phase = std::sin(phase.number * kRadiansOfDegree);
    return Outcome::of(offset.number + amplitude.number * at_phase);
}

// The value of the PWL `values` (time, value, ...) at the time `t`: the
// first value before the first time point, the last one after the last,
// linear in between.
Outcome pwl_at(Resolver& resolver, const Words& values, double t, std::size_t level) {
    const std::size_t points = values.size() / 2;
    if (points == 0) return no_value("the PWL has no point");
    Outcome t0 = word(resolver, values, 0, level);
    if (!t0.ok) return t0;
    Outcome v0 = word(resolver, values, 1, level);
    if (!v0.ok || t <= t0.number) return v0;
    for (std::size_t point = 1; point < points; ++point) {
        const Outcome t1 = word(resolver, values, 2 * point, level);
        if (!t1.ok) return t1;
        const Outcome v1 = word(resolver, values, 2 * point + 1, level);
        if (!v1.ok) return v1;
        if (t <= t1.number) {
            if (t1.number == t0.number) return v1;
            const double rise = (v1.number - v0.number) * (t - t0.number);
            return Outcome::of(v0.number + rise / (t1.number - t0.number));
        }
        t0 = t1;
        v0 = v1;
    }
    return v0;
}

// The delay of a PWL: `TD=` among its arguments `words`, else the `TD=`
// parameter `td` of the line, else 0
Outcome pwl_delay(Resolver& resolver, const Words& words, const ParamDef* td, std::size_t level) {
    for (string_view argument : words) {
        const std::size_t eq = argument.find('=');
        if (eq == string_view::npos) continue;
        const string_view key = trim_end(trim_start(argument.substr(0, eq)));
        if (!equals_ignore_case(key, "td")) continue;
        return resolver.eval_word(argument.substr(eq + 1), level);
    }
    if (td == nullptr) return Outcome::of(0.0);
    return resolver.eval_word(param_shown(resolver.db(), *td), level);
}

} // namespace

Outcome source_t0(Resolver& resolver, const ParamDef& function, const ParamDef* td,
                  std::size_t level) {
    const Database& db = resolver.db();
    const string_view written = db.name(function.name);
    const string name = ascii_lower(written);
    const string arguments = function.has_text ? span_text(db, function.text) : string();
    const Words words = argument_words(arguments);
    if (name == "pulse" || name == "exp" || name == "sffm") return word(resolver, words, 0, level);
    if (name == "sin") return sin_t0(resolver, words, level);
    if (name == "pwl") {
        const Outcome delay = pwl_delay(resolver, words, td, level);
        if (!delay.ok) return delay;
        return pwl_at(resolver, pwl_values(arguments), -delay.number, level);
    }
    // sa*(oc + sin(2*pi*fm*(t-td)))*sin(2*pi*fc*(t-td)): 0 at t=0 with no
    // delay (golden `src_fn_nodc`), and 0 before a delay (golden
    // `src_delay_scale`)
    if (name == "am") return Outcome::of(0.0);
    return no_value("the value of a " + string(written) + " source at t=0 is not resolved");
}

} // namespace spice::query
