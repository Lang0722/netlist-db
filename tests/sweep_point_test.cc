// The values that a sweep gives: to a parameter that no `.param` line defines, and to the
// circuit at one point (`Loop::set`). The rules are those of the decks of
// scripts/hspice_kit/analyses.
#include <gtest/gtest.h>

#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "spice/circuit.h"
#include "spice/levels.h"
#include "test_kit.h"
#include "text/number_text.h"

using namespace spice;

namespace {

using std::string;
using test_kit::build;

// The value of `expr` at the top level of `text`; NaN: it has none
double value(const string& text, const string& expr) {
    const auto deck = build(text);
    const EvalResult result = top_level(deck->netlist).scope.eval_text(expr);
    return result.ok ? result.value : std::nan("");
}

bool is_undefined(const string& text, const string& expr) {
    const auto deck = build(text);
    const EvalResult result = top_level(deck->netlist).scope.eval_text(expr);
    return !result.ok && result.error.kind == EvalError::Kind::Undefined;
}

// The circuit of `text`, at the point `points[k]` of each loop of its first analysis line
struct AtPoint : test_kit::Built {
    AtPoint(const string& text, const std::vector<Count>& points, bool share = true)
        : AtPoint(test_kit::build(text), points, share) {}
    AtPoint(std::unique_ptr<test_kit::Built> built, const std::vector<Count>& points, bool share)
        : test_kit::Built(std::move(*built)) {
        ElabOptions options;
        options.share_cells = share;
        elaborate(netlist, options, circuit);
        for (std::size_t k = points.size(); k-- > 0;) {
            circuit.analyses.front().loops[k].set(points[k], options.point);
            elaborate(netlist, options, circuit);
        }
    }

    Circuit circuit;

    // `x1.r1=2000 r2=5`: each resistor
    string resistors() const {
        string all;
        circuit.for_each_instance([&](const Instance& x) {
            for (const PassiveDevice& r : x.cell->resistors) {
                all += (all.empty() ? "" : " ") + x.full_name(r.name()) + "=" + plain_text(r.value);
            }
        });
        return all;
    }
};

} // namespace

// The start as the line writes it (`point_first_dc`, `point_first_lin`, `point_first_dec_down`,
// `point_first_poi`, `point_first_dc_param`)
TEST(NameOfASweepAlone, HasTheFirstValueOfTheLine) {
    const string v = "v1 a 0 1\nr1 a 0 1\n";
    EXPECT_EQ(value(v + ".dc k 3 5 1", "k*2"), 6);
    EXPECT_EQ(value(v + ".dc k lin 3 4 6", "k"), 4);
    EXPECT_EQ(value(v + ".dc k dec 2 100 1", "k"), 100);
    EXPECT_EQ(value(v + ".dc k poi 3 5 1 2", "k"), 5);
    EXPECT_EQ(value(v + ".param p=3\n.dc k 'p*2' 8 1", "k"), 6);
    EXPECT_EQ(value(v + ".dc v1 0 1 1 k 3 5 1", "k"), 3);
    EXPECT_EQ(value(v + ".tran 1n 2n sweep k 7 8 1", "K"), 7);
    EXPECT_EQ(value(v + ".ac lin 1 1k 1k sweep k 3 5 1", "k"), 3);
    EXPECT_EQ(value(v + ".dc r1 1 2 1", "r1"), 1);
    // the start of one reads the other (`point_first_chain`)
    EXPECT_EQ(value(v + ".dc q 'k*2' 8 1\n.tran 1n 2n sweep k 3 4 1", "q"), 6);
}

// A `.data` block defines its columns, also when no line uses it (`point_first_op_only`,
// `point_first_second_column`)
TEST(NameOfASweepAlone, HasTheFirstRowOfABlock) {
    const string data = ".data d1 q temp\n4 6\n5 7\n.enddata";
    EXPECT_EQ(value(data, "q"), 4);
    EXPECT_EQ(value(data, "temp"), 6);
    EXPECT_EQ(value(".if (1)\n" + data + "\n.endif", "q"), 4);
    // not one in a branch that is not taken, or in a body
    EXPECT_TRUE(is_undefined(".if (0)\n" + data + "\n.endif", "q"));
    EXPECT_TRUE(is_undefined(".subckt s p\n" + data + "\n.ends", "q"));
}

// The last line wins, a line over a block, and a `.param` over both
TEST(NameOfASweepAlone, WhichOneWins) {
    const string dc = ".dc k 3 5 1\n", tran = ".tran 1n 2n sweep k 7 8 1\n";
    const string data = ".data d1 k\n4\n.enddata\n", other = ".data d2 k\n6\n.enddata\n";
    EXPECT_EQ(value(dc + tran, "k"), 7);
    EXPECT_EQ(value(tran + dc, "k"), 3);
    EXPECT_EQ(value(dc + data, "k"), 3);
    EXPECT_EQ(value(data + dc, "k"), 3);
    EXPECT_EQ(value(data + other, "k"), 6);
    EXPECT_EQ(value(".dc k 3 5 1 sweep k 7 8 1", "k"), 7);
    EXPECT_EQ(value(dc + data + ".param k=9", "k"), 9);
}

// A source, `temp` and a `.param` function are no parameters (`point_source_as_param`,
// `point_temp_as_param`, `point_first_function`), and a later run is not this one
// (`point_first_alter`).
TEST(NameOfASweepAlone, WhatIsNoParameter) {
    const string v = "v1 a 0 1\nr1 a 0 1\n";
    EXPECT_TRUE(is_undefined(v + ".dc v1 3 5 1", "v1"));
    EXPECT_TRUE(is_undefined(v + ".dc temp 25 75 50", "temp"));
    EXPECT_EQ(value(v + ".dc temper 5 7 1", "temper"), 25);
    EXPECT_TRUE(is_undefined(v + ".param k(x)='x*2'\n.dc k 3 5 1", "k"));
    EXPECT_TRUE(is_undefined(v + ".alter\n.dc k 3 5 1", "k"));
}

// An `.if` condition does not read it, in a body and through another parameter too
// (`point_undefined_if`, `point_if_in_body`, `point_if_passed`, `point_if_through_param`)
TEST(NameOfASweepAlone, IsUndefinedInACondition) {
    const auto deck = build(".param q='k*2'\n.subckt s p w=k\nr1 p 0 1\n.ends\n.dc k 3 5 1");
    const TopLevel top = top_level(deck->netlist);
    EXPECT_EQ(top.scope.get("q").value, 6);
    for (const char* text : {"k > 0", "q > 0"}) {
        bool holds = false;
        EvalError error;
        EXPECT_FALSE(top.scope.condition(text, holds, error)) << text;
        EXPECT_EQ(error.kind, EvalError::Kind::Undefined) << text;
    }
}

// With `parhier=global` it is above the parameters of a subckt, as one of a `.param` line is
// (`point_first_default`, `point_first_passed`, `point_first_op_only`, `point_first_default_local`)
TEST(NameOfASweepAlone, HidesThoseOfTheSubckts) {
    const string cell = ".subckt s p k=9\nr1 p 0 'k'\n.ends\nx1 a s k=8\nv1 a 0 1\n";
    auto resistance = [&](const string& more) {
        const auto deck = build(cell + more);
        Circuit circuit;
        elaborate(deck->netlist, ElabOptions(), circuit);
        EXPECT_EQ(circuit.errors, 0u) << more;
        for (const Cell& c : circuit.cells) {
            if (!c.resistors.empty()) return c.resistors.front().value;
        }
        return std::nan("");
    };
    EXPECT_EQ(resistance(".op"), 8);
    EXPECT_EQ(resistance(".dc k 3 5 1"), 3);
    EXPECT_EQ(resistance(".data d1 k\n4\n.enddata"), 4);
    EXPECT_EQ(resistance(".option parhier=local\n.dc k 3 5 1"), 8);
}

// Another parameter, a value of an X line, a function, the DC value of a source and an `.ic`
// follow (`dc_param_chain`, `dc_param_passed`, `point_function`, `point_source`, `point_ic`).
TEST(CircuitAtAPoint, FollowsTheParameter) {
    const string deck = ".param k=1 q='k*2' f(x)='x*k'\n.subckt s p w=1\nr1 p 0 w\n.ends\n"
                        "x1 a s w='q+1'\nr2 a 0 'f(10)'\nv1 a 0 k\n.ic v(a)='k*0.1'\n"
                        ".dc k 1 3 1\n";
    EXPECT_EQ(AtPoint(deck, {}).resistors(), "r2=10 x1.r1=3");
    const AtPoint third(deck, {2});
    EXPECT_EQ(third.resistors(), "r2=30 x1.r1=7");
    const Cell& top = third.circuit.cells.back();
    EXPECT_EQ(top.voltage_sources.front().dc, 3);
    EXPECT_NEAR(third.circuit.start_voltages().front().second->value, 0.3, 1e-15);
}

// The bin of a MOSFET is the one of the length at the point (`point_bin`, `point_bin_none`).
TEST(CircuitAtAPoint, TakesTheBinOfThePoint) {
    const string deck = ".param k=0.5u\nm1 d g 0 0 nch w=10u l=k\nv1 d 0 1\nv2 g 0 1\n"
                        ".model nch.1 nmos level=54 lmin=0.1u lmax=1u wmin=0.1u wmax=100u\n"
                        ".model nch.2 nmos level=54 lmin=1u lmax=10u wmin=0.1u wmax=100u\n"
                        ".dc k poi 3 0.5u 2.5u 15u\n";
    auto model = [&](Count point) {
        const AtPoint at(deck, {point});
        const MosfetDevice& m = at.circuit.cells.back().mosfets.front();
        return string(at.circuit.models[m.model].name) + " " + std::to_string(at.circuit.errors);
    };
    EXPECT_EQ(model(0), "nch.1 0");
    EXPECT_EQ(model(1), "nch.2 0");
    EXPECT_EQ(model(2), "nch 1");
}

// The branch of an `.if` is that of the deck at every point, also in a body that gets the value
// from an X line (`dc_param_if`, `dc_param_if_passed`).
TEST(CircuitAtAPoint, KeepsTheBranchesOfTheDeck) {
    const string deck = ".param k=1\n.subckt s p w=1\n.if (w > 1)\nr1 p 0 '1000*w'\n.else\n"
                        "r1 p 0 '5000*w'\n.endif\n.ends\n"
                        "x1 a s w=k\nx2 a s w=2\nv1 a 0 1\n"
                        ".if (k > 1)\nr2 a 0 '10*k'\n.else\nr2 a 0 '50*k'\n.endif\n"
                        ".dc k 1 2 1\n";
    // at the second point `w` is 2 in both instances, and they are in two branches
    for (bool share : {true, false}) {
        EXPECT_EQ(AtPoint(deck, {0}, share).resistors(), "r2=50 x1.r1=5000 x2.r1=2000");
        EXPECT_EQ(AtPoint(deck, {1}, share).resistors(), "r2=100 x1.r1=10000 x2.r1=2000");
    }
}

// `temper` in a value, through a parameter and an X line (`point_temper_param`,
// `point_temper_passed`)
TEST(CircuitAtAPoint, FollowsTheTemperature) {
    const string deck = ".param t='temper*10'\n.subckt s p w=1\nr1 p 0 w\n.ends\nx1 a s w=temper\n"
                        "r2 a 0 t\nv1 a 0 1\n.dc temp 25 75 50\n";
    EXPECT_EQ(AtPoint(deck, {0}).resistors(), "r2=250 x1.r1=25");
    const AtPoint second(deck, {1});
    EXPECT_EQ(second.resistors(), "r2=750 x1.r1=75");
    EXPECT_EQ(second.circuit.temperature, 75);
    // The temperatures of a `.temp` line do not count there (`temp_with_dc_temp`)
    EXPECT_EQ(AtPoint(".temp 50 100\n" + deck, {1}).circuit.temperatures,
              std::vector<double>{75});
}

// With `parhier=local` a subckt keeps its own parameter of the name (`point_local_passed`,
// `dc_param_same_name`), with `global` it takes the one of the sweep
TEST(CircuitAtAPoint, FollowsParhier) {
    const string deck = ".param k=1\n.subckt s p k=5 w='k*10'\nr1 p 0 w\n.ends\n"
                        "x1 a s\nr2 a 0 k\nv1 a 0 1\n.dc k 1 2 1\n";
    EXPECT_EQ(AtPoint(deck, {1}).resistors(), "r2=2 x1.r1=20");
    EXPECT_EQ(AtPoint(".option parhier=local\n" + deck, {1}).resistors(), "r2=2 x1.r1=50");
}

// The numbers of the analysis lines follow too (`point_dc_stop`, `point_tran_stop`), so an
// inner loop has more points there than in the circuit of the netlist
// (`point_inner_param_stop`).
TEST(CircuitAtAPoint, HasTheLoopsOfThePoint) {
    const string deck = ".param k=1 q=0\nr1 a 0 '100+q'\nv1 a 0 1\n.dc q 0 k 1 sweep k 1 3 1\n"
                        ".tran 1n 'k*1n'\n";
    EXPECT_EQ(AtPoint(deck, {}).circuit.analyses[0].loops[0].points, 2u);
    const AtPoint last(deck, {3, 2});
    const std::vector<AnalysisPlan>& plans = last.circuit.analyses;
    EXPECT_EQ(plans[0].loops[0].points, 4u);
    EXPECT_EQ(plans[0].loops[1].points, 3u);
    EXPECT_NEAR(plans[1].intervals[0].stop, 3e-9, 1e-20);
    EXPECT_EQ(last.resistors(), "r1=103");
}

// HSPICE stops at the point where a value is no good (`point_m_zero`): it is an error there.
TEST(CircuitAtAPoint, HasTheErrorsOfThePoint) {
    const string deck = ".param k=1\n.subckt s p\nr1 p 0 1\n.ends\nx1 a s m=k\nv1 a 0 1\n"
                        ".dc k 1 0 -1\n";
    EXPECT_EQ(AtPoint(deck, {0}).circuit.errors, 0u);
    EXPECT_EQ(AtPoint(deck, {1}).circuit.errors, 1u);
}

// The first column of a block with the name `temp` is the temperature, and the parameter `temp`
// too (`point_data_temp_of_param`). A `.dc temp` leaves that parameter as it is
// (`sweep_param_temp`), and a column `temp` with another place is a parameter alone
// (`point_data_temp_second_param`).
TEST(CircuitAtAPoint, AColumnTempIsAParameterToo) {
    const string lines = ".param temp=5 k=1\nr1 a 0 'temp*k'\nr2 a 0 temper\nv1 a 0 1\n";
    auto second = [&](const string& sweep) { return AtPoint(lines + sweep, {1}).resistors(); };
    EXPECT_EQ(second(".data d1 temp\n25\n75\n.enddata\n.dc data=d1\n"), "r1=75 r2=75");
    EXPECT_EQ(second(".dc temp 25 75 50\n"), "r1=5 r2=75");
    EXPECT_EQ(second(".data d1 k temp\n1 25\n2 75\n.enddata\n.dc data=d1\n"), "r1=150 r2=25");
}

// `temper` is the name of no parameter: a loop with this name changes nothing
// (`point_dc_temper_read`, `point_data_temper_second`).
TEST(CircuitAtAPoint, ALoopNamedTemperChangesNothing) {
    const string lines = ".param k=1\nr1 a 0 temper\nr2 a 0 k\nv1 a 0 1\n";
    EXPECT_EQ(AtPoint(lines + ".dc temper 25 75 50\n", {1}).resistors(), "r1=25 r2=1");
    EXPECT_EQ(AtPoint(lines + ".data d1 k temper\n1 25\n2 75\n.enddata\n.dc data=d1\n", {1})
                  .resistors(),
              "r1=25 r2=2");
}

// In an `.ac data=` the first column is the frequency, and changes no parameter
// (`point_ac_data_first_param`); in a `sweep data=` it is a parameter
// (`point_ac_sweep_data_first_param`).
TEST(CircuitAtAPoint, TheColumnOfTheFrequencyIsNoParameter) {
    const string lines = ".param k=1 q=1\nr1 a 0 k\nr2 a 0 q\nv1 a 0 1 ac 1\n"
                         ".data d1 k q\n10 2\n20 4\n.enddata\n";
    EXPECT_EQ(AtPoint(lines + ".ac data=d1\n", {1}).resistors(), "r1=1 r2=4");
    EXPECT_EQ(AtPoint(lines + ".ac lin 1 1k 1k sweep data=d1\n", {0, 1}).resistors(),
              "r1=20 r2=4");
}

// Of two loops with one parameter the inner one counts (`point_parameter_twice`), and the value
// of a source is for the simulator.
TEST(CircuitAtAPoint, TheInnerLoopCounts) {
    const string twice = ".param k=1\nr1 a 0 k\nv1 a 0 1\n.dc k 1 2 1 sweep k 3 4 1\n";
    EXPECT_EQ(AtPoint(twice, {1, 0}).resistors(), "r1=2");
    const AtPoint source("r1 a 0 1\nv1 a 0 5\n.dc v1 1 2 1\n", {1});
    EXPECT_EQ(source.circuit.cells.back().voltage_sources.front().dc, 5);
}
