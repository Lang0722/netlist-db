// The value of a transient function at t=0.
#include "elab/source_t0.h"

#include <cmath>
#include <string>
#include <vector>

#include "spice/levels.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

class Arguments {
  public:
    Arguments(const ElementLine& line, const std::function<EvalResult(ValueRef)>& eval)
        : line_(line), args_(line.source().func_args), eval_(eval) {}

    std::size_t size() const { return args_.size(); }
    string_view text(std::size_t k) const {
        return trim_end(trim_start(line_.text(args_[k].text)));
    }

    // False with `out` set to why when the argument `k` has no value
    bool value(std::size_t k, double& number, SourceT0& out) const {
        if (k >= args_.size()) {
            out.status = SourceT0::Status::TooFewArguments;
            return false;
        }
        const TextValue& arg = args_[k];
        ValueRef value = arg.value.is_set() ? value_ref(*line_.file, arg.value)
                                            : ValueRef::of_expr(text(k));
        return of(value, number, out);
    }
    bool of(ValueRef value, double& number, SourceT0& out) const {
        EvalResult result = eval_(value);
        if (!result.ok) {
            out.status = SourceT0::Status::Failed;
            out.error = std::move(result.error);
            return false;
        }
        number = result.value;
        return true;
    }

  private:
    const ElementLine& line_;
    const std::vector<TextValue>& args_;
    const std::function<EvalResult(ValueRef)>& eval_;
};

SourceT0 value_of(double value) {
    SourceT0 out;
    out.status = SourceT0::Status::Value;
    out.value = value;
    return out;
}

SourceT0 first(const Arguments& args) {
    SourceT0 out;
    double value = 0;
    return args.value(0, value, out) ? value_of(value) : out;
}

SourceT0 sin_t0(const Arguments& args) {
    constexpr double kRadiansOfDegree = 3.14159265358979323846 / 180.0;
    SourceT0 out;
    double offset = 0;
    double phase = 0;
    double amplitude = 0;
    if (!args.value(0, offset, out)) return out;
    if (args.size() <= 5) return value_of(offset);
    if (!args.value(5, phase, out)) return out;
    if (phase == 0.0) return value_of(offset);
    if (!args.value(1, amplitude, out)) return out;
    return value_of(offset + amplitude * std::sin(phase * kRadiansOfDegree));
}

// `TD=` among the arguments, else on the line, else 0
bool pwl_delay(const ElementLine& line, const Arguments& args, double& delay, SourceT0& out) {
    for (std::size_t k = 0; k < args.size(); ++k) {
        const string_view word = args.text(k);
        const std::size_t eq = word.find('=');
        if (eq == string_view::npos || !equals_ignore_case(trim_end(word.substr(0, eq)), "td")) {
            continue;
        }
        return args.of(ValueRef::of_expr(trim_start(word.substr(eq + 1))), delay, out);
    }
    for (const KeyValue& kv : line.source().params) {
        if (equals_ignore_case(line.text(kv.key), "td")) {
            return args.of(value_ref(*line.file, kv.value), delay, out);
        }
    }
    delay = 0;
    return true;
}

SourceT0 pwl_t0(const ElementLine& line, const Arguments& args) {
    SourceT0 out;
    double delay = 0;
    if (!pwl_delay(line, args, delay, out)) return out;
    const double t = -delay;
    // The time and value words come before the repeat flag `R` and the keys.
    std::size_t words = 0;
    while (words < args.size() && args.text(words).find('=') == string_view::npos &&
           !equals_ignore_case(args.text(words), "r")) {
        ++words;
    }
    const std::size_t points = words / 2;
    if (points == 0) {
        out.status = SourceT0::Status::NoPoint;
        return out;
    }
    double t0 = 0;
    double v0 = 0;
    if (!args.value(0, t0, out) || !args.value(1, v0, out)) return out;
    if (t <= t0) return value_of(v0);
    for (std::size_t point = 1; point < points; ++point) {
        double t1 = 0;
        double v1 = 0;
        if (!args.value(2 * point, t1, out) || !args.value(2 * point + 1, v1, out)) return out;
        if (t <= t1) {
            if (t1 == t0) return value_of(v1);
            return value_of(v0 + (v1 - v0) * (t - t0) / (t1 - t0));
        }
        t0 = t1;
        v0 = v1;
    }
    return value_of(v0);
}

} // namespace

SourceT0 source_value_at_t0(const ElementLine& line,
                            const std::function<EvalResult(ValueRef)>& eval) {
    const Source& source = line.source();
    const std::string name = ascii_lower(line.text(source.func_name));
    const Arguments args(line, eval);
    if (name == "pulse" || name == "exp" || name == "sffm") return first(args);
    if (name == "sin") return sin_t0(args);
    if (name == "pwl") return pwl_t0(line, args);
    if (name == "am") return value_of(0.0);
    return SourceT0{};
}

} // namespace spice
