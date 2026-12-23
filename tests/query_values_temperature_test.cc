// `temper`, `.temp`, `.option tnom` and TC values at a temperature that is
// not TNOM; `time` and `hertz` at `.op`.
#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <tuple>
#include <vector>

#include "query_values.h"

using namespace query_values;
using std::string;

// `temper` is the first `.temp` value, else 25, with a caveat (decks `temper`,
// `temper_default`).
TEST(ValuesTemperature, TemperValueAndCaveat) {
    for (const auto& [name, t, shown_t] : std::vector<std::tuple<string, double, string>>{
             {"temper", 50.0, "50"}, {"temper_default", 25.0, "25"}}) {
        Net net = load_deck(name);
        for (const char* path : {"r1", "r2"}) {
            const Resolved r = param_of(net, path, "r");
            EXPECT_EQ(value_of(r), 100.0 + t) << name << " " << path;
            bool found = false;
            for (const string& c : r.caveats)
                found |= contains(c, "temper") && contains(c, shown_t);
            EXPECT_TRUE(found) << name << " " << path << ": " << joined(r.caveats);
            EXPECT_TRUE(std::any_of(r.chain.begin(), r.chain.end(), [](const ChainStep& s) {
                return s.kind == StepKind::Builtin;
            }));
        }
    }
}

// `temper`: the first `.temp` value (any spelling that HSPICE reads as
// `.temp`), else the last `.option tnom` number, else 25 (decks `t_tnom_op`,
// `p_option_tnom`, `ab_temp_*`).
TEST(ValuesTemperature, TemperSpellingsAndTnom) {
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
TEST(ValuesTemperature, TempValueForms) {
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
    }
}

// `time` and `hertz` with no definition read 0 in a value, as HSPICE gives
// them at `.op` (decks `p_time_in_expr`, `sv_hertz*`). A `.param` of the
// name wins.
TEST(ValuesTemperature, TimeAndHertzReadZero) {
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

// `dtemp=`, `scale=` and `.option tnom` with a TC (deck `tc_tnom_dtemp`), the
// `.op` value of a swept parameter (`sweep_op`), and a body `.param` that names
// itself under GLOBAL (`body_self_ref_global`).
TEST(ValuesTemperature, TcAndSweepProbes) {
    Net net = load_deck("tc_tnom_dtemp");
    EXPECT_EQ(value(net, "r2", "dtemp"), 20.0);
    EXPECT_EQ(value(net, "r5", "scale"), 2.0);
    EXPECT_TRUE(caveats_hold(param_of(net, "r1", "r"), "the temperature is 125 (TNOM 50)"));
    EXPECT_TRUE(caveats_hold(param_of(net, "r2", "r"), "125 + DTEMP 20 (TNOM 50)"));
    // the `.op` value of a swept parameter is the deck value
    net = load_deck("sweep_op");
    for (const auto& [name, want, via] : std::vector<std::tuple<string, double, string>>{
             {"r1", 2000.0, "`pv` is swept by .dc"},
             {"r2", 3000.0, "`pd` is swept by .tran"},
             {"r3", 4000.0, "`pv` is swept by .dc"},
         }) {
        const Resolved r = param_of(net, name, "r");
        EXPECT_EQ(value_of(r), want) << name;
        bool found = false;
        for (const string& c : r.caveats) {
            found |= contains(c, via) && ends_with(c, "which is the `.op` value") &&
                     !contains(c, "not probed") && !contains(c, "before the sweep");
        }
        EXPECT_TRUE(found) << name << ": " << joined(r.caveats);
    }
    net = load_deck("body_self_ref_global");
    EXPECT_EQ(net.summary().errors, 0u);
    EXPECT_EQ(value(net, "x1.r1", "r"), 4.0);
    EXPECT_EQ(value(net, "x2.r1", "r"), 4.0);
}
