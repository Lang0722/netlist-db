// The values that a sweep gives: to a parameter that no `.param` line defines, and to the
// circuit at one point. The rules are those of the decks of scripts/hspice_kit/analyses.
#include <gtest/gtest.h>

#include <cmath>
#include <string>

#include "spice/circuit.h"
#include "spice/levels.h"
#include "test_kit.h"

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
