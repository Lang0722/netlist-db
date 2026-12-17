// `temper`, `.temp`, `.option tnom` and TC values at a temperature that is
// not TNOM; `time` and `hertz` at `.op`.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "query_golden.h"

using namespace query_golden;
using std::string;

namespace {

// The number that `text` is, whole
std::optional<double> number_of(const string& text) {
    if (text.empty()) return std::nullopt;
    char* end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    if (end != text.c_str() + text.size()) return std::nullopt;
    return value;
}

// The `.op` value of the caveat `TC1/TC2 are set ... dT^2) = <value> ...`
std::optional<double> adjusted_value(const string& caveat) {
    const string head = "TC1/TC2 are set";
    if (!starts_with(caveat, head)) return std::nullopt;
    const string rest = caveat.substr(head.size());
    EXPECT_TRUE(contains(rest, "TNOM 50") && contains(rest, "`tc_tnom_dtemp`")) << rest;
    const string mark = "dT^2) = ";
    const std::size_t at = rest.find(mark);
    if (at == string::npos) return std::nullopt;
    const string tail = rest.substr(at + mark.size());
    return number_of(tail.substr(0, tail.find(' ')));
}

} // namespace

// `temper` is the first `.temp` value, else 25, with a caveat (golden
// `temper`, `temper_default`).
TEST(GoldenTemperature, TemperValueAndCaveat) {
    for (const auto& [name, t, shown_t] : std::vector<std::tuple<string, double, string>>{
             {"temper", 50.0, "50"}, {"temper_default", 25.0, "25"}}) {
        Net net = golden(name);
        for (const char* path : {"r1", "r2"}) {
            const Resolved r = param_of(net, path, "r");
            EXPECT_EQ(value_of(r), 100.0 + t) << name << " " << path;
            EXPECT_TRUE(std::any_of(
                r.caveats.begin(), r.caveats.end(),
                [&](const string& c) { return contains(c, "temper") && contains(c, shown_t); }))
                << name << " " << path << ": " << joined(r.caveats);
            EXPECT_TRUE(std::any_of(r.chain.begin(), r.chain.end(), [](const ChainStep& s) {
                return s.kind == StepKind::Builtin;
            }));
        }
    }
}

// `temper`: the first `.temp` value (any spelling that HSPICE reads as
// `.temp`), else the last `.option tnom` number, else 25 (decks `t_tnom_op`,
// `p_option_tnom`, `ab_temp_*`).
TEST(GoldenTemperature, TemperSpellingsAndTnom) {
    auto deck = [](const string& option) {
        return "* t\n" + option +
               "\n.model n nmos level=54\nM1 d g 0 0 n l='(1+temper/100)*1u' w=1u\nV1 d 0 "
               "1\n.end\n";
    };
    TempFolder folder;
    for (const auto& [name, option, l] : std::vector<std::tuple<string, string, double>>{
             {"tnom50", ".option tnom=50", 1.5e-6},
             {"tnom27", ".options tnom=27", 1.27e-6},
             {"temperature", ".temperature 75", 1.75e-6},
             {"te", ".te 75", 1.75e-6},
             {"temp_tnom", ".temp 75\n.option tnom=50", 1.75e-6},
         }) {
        Net net = load_text(folder, name, deck(option));
        const Resolved p = param_of(net, "m1", "l");
        EXPECT_TRUE(p.has_value) << name;
        approx(p.value, l);
        if (starts_with(name, "tnom")) {
            EXPECT_TRUE(caveats_hold(p, "`.option tnom`")) << name << ": " << joined(p.caveats);
        }
    }
    // HSPICE: with `.option tnom=27` and no `.temp`, the run is at 27, so a
    // TC changes nothing and R1 is 1k
    Net net = load_text(folder, "tc_tnom27",
                        "* t\n.option tnom=27\nv1 a 0 1\nR1 a 0 1k tc1=0.004\n.op\n.end\n");
    Resolved r = param_of(net, "r1", "r");
    EXPECT_EQ(value_of(r), 1000.0);
    EXPECT_FALSE(caveats_hold(r, "992")) << joined(r.caveats);
    // TNOM and the run temperature come from one `.option tnom`: the last
    // top-level one with a number, as the model selector reads it
    net = load_text(folder, "tc_tnom_expr",
                    "* t\n.option tnom=30\n.option tnom='20+7'\nv1 a 0 1\nR1 a 0 1k "
                    "tc1=0.004\n.op\n.end\n");
    r = param_of(net, "r1", "r");
    EXPECT_FALSE(caveats_hold(r, "TC1/TC2 are set")) << joined(r.caveats);
}

// `.temp` values are split at commas, and a `$` right after the number
// starts a comment. HSPICE P-2019.06 runs each of these at 50 first.
TEST(GoldenTemperature, TempValueForms) {
    TempFolder folder;
    for (const auto& [name, line, more] : std::vector<std::tuple<string, string, bool>>{
             {"comma", ".temp 50,75", true},
             {"comma_space", ".temp 50, 75", true},
             {"comma_end", ".temp 50,", false},
             {"dollar_tight", ".temp 50$room", false},
             {"dollar_space", ".temp 50 $room", false},
         }) {
        Net net =
            load_text(folder, name, "* t\n" + line + "\n.param pt='temper*1u'\nR1 1 0 1k\n.end\n");
        const Resolved p = net.resolve_param("", "pt").get();
        EXPECT_TRUE(p.has_value) << name;
        approx(p.value, 50e-6);
        EXPECT_EQ(caveats_hold(p, "more than one temperature"), more)
            << name << ": " << joined(p.caveats);
        const std::vector<DiagnosticRow> d = net.diagnostics(std::nullopt).get().items;
        EXPECT_TRUE(of_code(d, "temp_not_read").empty()) << name << ": " << shown(d);
    }
}

// `time` and `hertz` with no definition read 0 in a value, as HSPICE gives
// them at `.op` (decks `p_time_in_expr`, `sv_hertz*`). A `.param` of the
// name wins.
TEST(GoldenTemperature, TimeAndHertzReadZero) {
    TempFolder folder;
    Net net = load_text(folder, "time_hertz",
                        "* t\n.model n nmos level=54\n.param b='time+1u' h='hertz+2u'\n"
                        "M2 d g 0 0 n l=b w=h\nV1 d 0 1\n.end\n");
    const ElementParams ep = net.resolve_element("m2").get();
    for (const auto& [key, want] :
         std::vector<std::pair<string, double>>{{"l", 1e-6}, {"w", 2e-6}}) {
        const Resolved p = param(ep, key);
        EXPECT_TRUE(p.has_value) << key;
        approx(p.value, want);
        EXPECT_TRUE(caveats_hold(p, "`.op`")) << key << ": " << joined(p.caveats);
    }
    net = load_text(folder, "time_param", "* t\n.param time=2u b='time+1u'\nR1 1 0 1k\n.end\n");
    const Resolved b = net.resolve_param("", "b").get();
    EXPECT_TRUE(b.has_value);
    approx(b.value, 3e-6);
}

// The other 8b-G probes and the probes of the seventh review that agree with
// the tool: TNOM, `dtemp=` and `scale=` with a TC (golden `tc_tnom_dtemp`),
// the `.op` value of a swept parameter (`sweep_op`), and a body `.param`
// that names itself under GLOBAL (`body_self_ref_global`).
TEST(GoldenTemperature, GoldenTcAndSweepProbes) {
    Net net = golden("tc_tnom_dtemp");
    const Json exp = expected("tc_tnom_dtemp");
    ASSERT_EQ(exp["extra"]["tc"].type(), Json::Type::Object);
    for (const auto& [name, tc] : exp["extra"]["tc"].object()) {
        const ElementParams ep = net.resolve_element(name).get();
        for (const auto& [key, want] : tc.object()) {
            const Resolved p = param(ep, key);
            EXPECT_TRUE(p.has_value) << name << "." << key;
            approx(p.value, want.number().value_or(0));
        }
        const std::vector<const Json*> resistors = exp["resistors"].array();
        const auto row = std::find_if(resistors.begin(), resistors.end(),
                                      [&](const Json* r) { return (*r)["path"].string() == name; });
        ASSERT_NE(row, resistors.end()) << name;
        const std::optional<double> op = (**row)["value"].number();
        ASSERT_TRUE(op) << name;
        const Resolved r = param(ep, "r");
        if (name == "r6") {
            // `dtemp=-75` puts the element at TNOM: the `.op` value is the
            // value as written
            approx(*op, 1000.0);
            EXPECT_FALSE(caveats_hold(r, "TC1/TC2")) << joined(r.caveats);
            continue;
        }
        // the `.op` value in the caveat (the listing rounds it to 5 digits)
        std::optional<double> adjusted;
        for (const string& c : r.caveats) {
            adjusted = adjusted_value(c);
            if (adjusted) break;
        }
        ASSERT_TRUE(adjusted) << name << ": no caveat with the value " << *op << ": "
                              << joined(r.caveats);
        approx(*adjusted, *op);
    }
    EXPECT_TRUE(caveats_hold(param_of(net, "r2", "r"), "125 + DTEMP 20"));
    // the `.op` value of a swept parameter is the deck value
    net = golden("sweep_op");
    for (const auto& [name, want, via] : std::vector<std::tuple<string, double, string>>{
             {"r1", 2000.0, "`pv` is swept by .dc"},
             {"r2", 3000.0, "`pd` is swept by .tran"},
             {"r3", 4000.0, "`pv` is swept by .dc"},
         }) {
        const Resolved r = param_of(net, name, "r");
        EXPECT_EQ(value_of(r), want) << name;
        EXPECT_TRUE(std::any_of(r.caveats.begin(), r.caveats.end(),
                                [&](const string& c) {
                                    return contains(c, via) &&
                                           ends_with(c, "which is the `.op` value") &&
                                           !contains(c, "not probed") &&
                                           !contains(c, "before the sweep");
                                }))
            << name << ": " << joined(r.caveats);
    }
    net = golden("body_self_ref_global");
    EXPECT_EQ(net.summary().errors, 0u);
    EXPECT_EQ(value(net, "x1.r1", "r"), 4.0);
    EXPECT_EQ(value(net, "x2.r1", "r"), 4.0);
}
