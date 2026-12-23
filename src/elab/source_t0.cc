// The value of a transient function at t=0.
#include "elab/source_t0.h"

#include <cmath>
#include <string>
#include <vector>

#include "element/source_function.h"
#include "spice/levels.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

class Arguments {
  public:
    Arguments(const ElementLine& line, const std::function<EvalResult(ValueRef)>& eval)
        : line_(line), args_(line.source().func_args), eval_(eval) {}

    string_view function() const { return line_.text(line_.source().func_name); }
    std::size_t size() const { return args_.size(); }

    // False with `out` set to why when the argument `k` has no value
    bool value(std::size_t k, double& number, SourceT0& out) const {
        if (k >= args_.size()) {
            out.status = SourceT0::Status::TooFewArguments;
            return false;
        }
        return of(source_argument(line_, k), number, out);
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
    const std::vector<Value>& args_;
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

SourceT0 wave_t0(const Arguments& args, double (*wave)(double)) {
    constexpr double kRadiansOfDegree = 3.14159265358979323846 / 180.0;
    SourceT0 out;
    double offset = 0;
    double phase = 0;
    double amplitude = 0;
    if (!args.value(0, offset, out)) return out;
    if (args.size() > 5 && !args.value(5, phase, out)) return out;
    const double factor = wave(phase * kRadiansOfDegree);
    if (factor == 0.0) return value_of(offset);
    if (!args.value(1, amplitude, out)) return out;
    return value_of(offset + amplitude * factor);
}

// `TD=` among the arguments, else on the line, else 0
bool pwl_delay(const ElementLine& line, const Arguments& args, double& delay, SourceT0& out) {
    for (const auto* params : {&line.source().func_params, &line.source().params}) {
        for (const KeyValue& kv : *params) {
            if (equals_ignore_case(line.text(kv.key), "td")) {
                return args.of(value_ref(*line.file, kv.value), delay, out);
            }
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
    const std::size_t points = line.source().func_values / 2;
    if (points == 0) {
        out.status = SourceT0::Status::NoPoint;
        return out;
    }
    const std::size_t value_first = equals_ignore_case(args.function(), "pl") ? 1 : 0;
    double t0 = 0;
    double v0 = 0;
    for (std::size_t point = 0; point < points; ++point) {
        double t1 = 0;
        double v1 = v0;
        const std::size_t value = 2 * point + 1 - value_first;
        if (!args.value(2 * point + value_first, t1, out)) return out;
        if (!is_no_connection(line, value) && !args.value(value, v1, out)) return out;
        if (t <= t1) {
            if (point == 0 || t1 == t0) return value_of(v1);
            return value_of(v0 + (v1 - v0) * (t - t0) / (t1 - t0));
        }
        t0 = t1;
        v0 = v1;
    }
    return value_of(v0);
}

} // namespace

ValueRef source_argument(const ElementLine& line, std::size_t k) {
    const Value& arg = line.source().func_args[k];
    if (arg.is_set()) return value_ref(*line.file, arg);
    return ValueRef::of_expr(trim_end(trim_start(line.text(arg.text()))));
}

bool is_no_connection(const ElementLine& line, std::size_t k) {
    return equals_ignore_case(line.text(line.source().func_name), "pwlz") &&
           equals_ignore_case(line.text(line.source().func_args[k].written()), "z");
}

SourceT0 source_value_at_t0(const ElementLine& line,
                            const std::function<EvalResult(ValueRef)>& eval) {
    const Arguments args(line, eval);
    const string_view name = args.function();
    if (is_one_of(name, {"pulse", "pu", "exp", "sffm"})) return first(args);
    if (equals_ignore_case(name, "sin")) return wave_t0(args, std::sin);
    if (equals_ignore_case(name, "cos")) return wave_t0(args, std::cos);
    if (is_pwl_function(name)) return pwl_t0(line, args);
    if (equals_ignore_case(name, "am")) return value_of(0.0);
    return SourceT0{};
}

} // namespace spice
