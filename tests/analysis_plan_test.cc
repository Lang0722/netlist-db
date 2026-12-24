// What the analysis lines of a deck run (spice/analysis_plan.h): the points of the loops, what
// each loop changes, and the numbers that HSPICE rejects. The names in the comments are
// decks of tests/hspice.
#include <gtest/gtest.h>

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "spice/design.h"
#include "temp_folder.h"

using namespace spice;

namespace {

using std::string;

// The circuit of `text`: a source `v1`, one in the instance `x1`, and the parameters `k` and `n`
Design build(const string& text) {
    TempFolder folder;
    const string deck = "* test\n.param k=1 n=3\nv1 a 0 1\nr1 a 0 1\n"
                        ".subckt s p\nI2 p 0 1\n.ends\nX1 a s\n" + text + "\n";
    return Design({folder.write("deck.sp", deck).string()});
}

string number(double x) {
    char text[32];
    std::snprintf(text, sizeof text, "%.6g", x);
    return text;
}

string shown(const LoopVariable& v) {
    switch (v.kind) {
    case LoopVariable::Kind::Parameter: return "param " + string(v.name);
    case LoopVariable::Kind::Source:
        return "source " + v.instance + (v.instance.empty() ? "" : ".") + string(v.source->name());
    case LoopVariable::Kind::Temperature: return "temperature";
    case LoopVariable::Kind::Frequency: return "frequency";
    case LoopVariable::Kind::Time: return "time";
    case LoopVariable::Kind::Run: return "run";
    }
    return "?";
}

// `source v1: 0 0.5 1`; with more variables the values of a point are joined: `1,25 2,75`
string shown(const Loop& loop) {
    string out;
    for (const LoopVariable& v : loop.variables) out += (out.empty() ? "" : ", ") + shown(v);
    out += ":";
    for (Count point = 0; point < loop.points; ++point) {
        for (std::size_t k = 0; k < loop.variables.size(); ++k) {
            out += (k == 0 ? " " : ",") + number(loop.value(point, k));
        }
    }
    return out;
}

// The analyses of the first run, one after the other
std::vector<string> plans(const Design& design) {
    std::vector<string> out;
    for (const AnalysisPlan& plan : design.circuit.analyses) {
        string text((*plan.line).text((*plan.line)->name));
        for (const Loop& loop : plan.loops) {
            text += (&loop == plan.loops.data() ? " " : " | ") + shown(loop);
        }
        for (const AnalysisPlan::Interval& i : plan.intervals) {
            text += " " + number(i.step) + ".." + number(i.stop);
        }
        if (plan.start > 0) text += " from " + number(plan.start);
        for (double time : plan.times) text += " " + number(time);
        if ((*plan.line)->uic) text += " uic";
        out.push_back(text);
    }
    return out;
}

// `error` or `warning` and the message of each problem of the circuit
std::vector<string> problems(const Design& design) {
    std::vector<string> out;
    for (const ElabProblem& p : design.circuit.problems) {
        out.push_back((p.is_error ? "error: " : "warning: ") + p.message);
    }
    return out;
}

using Cases = std::vector<std::pair<string, string>>; // a line, and what it runs

// Each line is one analysis, with no problem
void check(const Cases& cases) {
    for (const auto& [line, want] : cases) {
        SCOPED_TRACE(line);
        const Design design = build(line);
        EXPECT_EQ(plans(design), std::vector<string>{want});
        EXPECT_EQ(problems(design), std::vector<string>());
    }
}

// Each line has the one problem that starts with the text beside it
void check_problem(const Cases& cases, std::size_t analyses) {
    for (const auto& [line, want] : cases) {
        SCOPED_TRACE(line);
        const Design design = build(line);
        EXPECT_EQ(plans(design).size(), analyses);
        const std::vector<string> found = problems(design);
        ASSERT_EQ(found.size(), 1u);
        EXPECT_EQ(found[0].substr(0, want.size()), want);
    }
}

} // namespace

TEST(AnalysisPlan, StepsOfASweep) {
    check({
        {".dc v1 1 2 0.5", "dc source v1: 1 1.5 2"},
        {".dc v1 1 0 0.5", "dc source v1: 1 0.5 0"},            // dc_back
        {".dc v1 1 0 -0.5", "dc source v1: 1 0.5 0"},           // dc_back_negative
        {".dc v1 0 1 0.3", "dc source v1: 0 0.3 0.6 0.9"},      // dc_uneven
        {".dc v1 1 1 1", "dc source v1: 1"},                    // dc_one_point
        // The last point is there when it is no more than 1e-6 of a step away
        {".dc v1 0 0.3 0.1", "dc source v1: 0 0.1 0.2 0.3"},    // dc_last_d
        {".dc v1 0 1 0.3333334", "dc source v1: 0 0.333333 0.666667 1"}, // dc_last_c
        {".dc v1 0 1 0.333334", "dc source v1: 0 0.333334 0.666668"},    // dc_last_b
        // The numbers can be expressions
        {".dc v1 0 'n*2' n", "dc source v1: 0 3 6"},
    });
}

TEST(AnalysisPlan, PointsOfASweep) {
    check({
        {".dc v1 lin 3 0 1", "dc source v1: 0 0.5 1"},          // dc_lin
        {".dc v1 lin n 1 0", "dc source v1: 0 0.5 1"},          // dc_lin_param, dc_lin_back
        {".dc v1 lin 1 0 1", "dc source v1: 0"},                // dc_lin_one
        {".dc v1 lin 1 2 1", "dc source v1: 1"},                // dc_lin_one_back
        {".dc v1 lin 2.7 0 1", "dc source v1: 0 0.588235"},     // dc_lin_fraction
        {".dc v1 poi 3 5 1 2", "dc source v1: 5 1 2"},          // dc_poi
        // `dec` and `oct` end at the stop, and go up
        {".dc v1 dec 2 1 100", "dc source v1: 1 3.16228 10 31.6228 100"}, // dc_dec
        {".dc v1 dec 3 1 50", "dc source v1: 1 2.15443 4.64159 10 21.5443 46.4159 50"},
        {".dc v1 dec 2 100 1", "dc source v1: 1 3.16228 10 31.6228 100"}, // dc_dec_back
        {".dc v1 dec 2.7 1 10", "dc source v1: 1 2.34623 5.50479 10"},    // dc_dec_fraction
        {".dc v1 oct 2 1 5", "dc source v1: 1 1.41421 2 2.82843 4 5"},    // dc_oct_uneven
        // The frequencies of `dec` and `oct` go past a stop that they do not meet
        {".ac dec 2 1k 50k", "ac frequency: 1000 3162.28 10000 31622.8 100000"}, // ac_dec_uneven
        {".ac dec 2 1k 100k", "ac frequency: 1000 3162.28 10000 31622.8 100000"},
        {".ac oct 2 1k 5k", "ac frequency: 1000 1414.21 2000 2828.43 4000 5656.85"},
        {".ac dec 1 1k 10", "ac frequency: 10 100 1000"},       // ac_back
        {".ac lin 3 0 2k", "ac frequency: 0 1000 2000"},        // ac_lin_zero_start
        {".ac lin 3 -1k 1k", "ac frequency: -1000 0 1000"},     // ac_lin_negative
        {".ac poi 2 1k 5", "ac frequency: 1000 5"},
    });
    // A decade is met with no rounding
    const Design design = build(".dc v1 dec 10 1 1000"); // dc_dec_exact
    const Loop& loop = design.circuit.analyses.at(0).loops.at(0);
    ASSERT_EQ(loop.points, 31u);
    EXPECT_EQ(loop.value(20), 100.0);
    EXPECT_EQ(loop.value(30), 1000.0);
}

TEST(AnalysisPlan, WhatALoopChanges) {
    check({
        {".dc x1.i2 0 1 1", "dc source X1.I2: 0 1"},            // dc_in_instance, dc_current
        {".dc k 1 2 1", "dc param k: 1 2"},
        {".dc TEMP 25 75 50", "dc temperature: 25 75"},         // dc_temp
        // The first variable is the inner loop
        {".dc v1 1 2 1 temp 5 6 1", "dc source v1: 1 2 | temperature: 5 6"}, // dc_two
        {".dc v1 1 2 1 sweep k 5 6 1", "dc source v1: 1 2 | param k: 5 6"},
        {".ac lin 1 1k 2k sweep k 1 3 2", "ac frequency: 1000 | param k: 1 3"},
        {".tran 1n 2n sweep v1 1 2 1", "tran source v1: 1 2 1e-09..2e-09"},
        // The runs of a Monte Carlo loop
        {".dc v1 1 1 1 monte=2", "dc source v1: 1 | run: 1 2"},
        {".dc v1 1 1 1 sweep monte=2 firstrun=n", "dc source v1: 1 | run: 3 4"},
        {".dc v1 1 1 1 sweep monte=list(1:2 4)", "dc source v1: 1 | run: 1 2 4"},
        {".dc v1 1 1 1 sweep monte=list(1:3 3)", "dc source v1: 1 | run: 1 2 3"},
        // (from here on `run + 1` is `run`)
        {".dc v1 1 1 1 sweep monte=list(9007199254740992)", "dc source v1: 1 | run: 9.0072e+15"},
        {".dc v1 1 1 1 sweep monte=2.7 firstrun=2.7", "dc source v1: 1 | run: 2 3"},
        {".dc monte=n", "dc run: 1 2 3"},                       // dc_monte_first
        // The number of points is not known before the run
        {".dc v1 1 1 1 sweep optimize=o results=r model=m", "dc source v1: 1 | :"},
    });
}

// Decks `monte_*`
TEST(AnalysisPlan, TheRunsThatHspiceIgnoresOrRejects) {
    check_problem({{".dc monte=2 firstrun=0", "warning: `.dc monte=2 firstrun=0`: HSPICE ignores"},
                   {".dc monte=-2", "warning: `.dc monte=-2`: HSPICE ignores"}},
                  1);
    EXPECT_EQ(plans(build(".dc monte=2 firstrun=0")), std::vector<string>{"dc run: 1 2"});
    EXPECT_EQ(plans(build(".dc monte=-2")), std::vector<string>{"dc run: 1"});
    check_problem(
        {
            {".dc monte=0.5", "error: `.dc monte=0.5`: no run"},
            {".dc monte=2 firstrun=nosuch", "error: `.dc monte=2 firstrun=nosuch`: "},
            {".dc monte=list(0 1)", "error: `.dc monte=list(0 1)`: the first run is 1"},
            {".dc monte=list(4 2)", "error: `.dc monte=list(4 2)`: the runs do not go up"},
            {".dc monte=list(4:2)", "error: `.dc monte=list(4:2)`: the runs do not go up"},
            {".dc monte=list(1:3 2)", "error: `.dc monte=list(1:3 2)`: the runs do not go up"},
            {".dc monte=list(1:99999999999)", "error: `.dc monte=list(1:99999999999)`: more than"},
        },
        0);
}

// An encrypted block can define a function as well as a parameter
TEST(AnalysisPlan, ANameThatAnEncryptedBlockCanDefine) {
    const string block = ".prot freelib\nx1234\n.unprot\n";
    check_problem({{block + ".tran 1n nosuch", "warning: `.tran 1n nosuch`: "},
                   {block + ".tran 1n 'nofun(1)'", "warning: `.tran 1n 'nofun(1)'`: "}},
                  0);
}

// The first column of a `.data` block can be the temperature, the frequency or the time. The
// others are parameters (`data_temp`, `ac_data_second`, `tran_data_no_time`, `dc_data_two`).
TEST(AnalysisPlan, TheColumnsOfADataBlock) {
    const string two = ".data d k n\n1 2\n3 4\n.enddata\n";
    const string temp = ".data d Temper k\n25 1\n75 2\n.enddata\n";
    check({
        {two + ".dc data=D", "dc param k, param n: 1,2 3,4"},
        {two + ".dc v1 1 1 1 sweep data=d", "dc source v1: 1 | param k, param n: 1,2 3,4"},
        {two + ".ac data=d", "ac frequency, param n: 1,2 3,4"},
        {temp + ".dc data=d", "dc temperature, param k: 25,1 75,2"},
        {temp + ".tran 1n 1n sweep data=d", "tran temperature, param k: 25,1 75,2 1e-09..1e-09"},
        {".data d time\n0\n1n\n.enddata\n.tran data=d sweep k 1 2 1",
         "tran time: 0 1e-09 | param k: 1 2"},
        {".data d k dataform\n'n*2'\nn\n.enddata\n.dc data=d", "dc param k: 6 3"},
        // The blocks of the deck have one list of names (data_in_body, data_in_if)
        {".subckt q p\n.data d k\n7\n.enddata\nr1 p 0 1\n.ends\nx2 a q\n.dc data=d",
         "dc param k: 7"},
        {".if (n==3)\n.data d k\n7\n.enddata\n.endif\n.dc data=d", "dc param k: 7"},
    });
    check_problem(
        {
            // dc_data_unknown, data_in_if_not
            {".dc data=nosuch", "error: `.dc data=nosuch`: no `.data` block has the name `nosuch`"},
            {".if (n==4)\n.data d k\n7\n.enddata\n.endif\n.dc data=d",
             "error: `.dc data=d`: no `.data` block has the name `d`"},
            // tran_data_back, tran_data_same
            {".data d time\n0\n2n\n1n\n.enddata\n.tran data=d",
             "error: `.tran data=d`: the times do not go up"},
            {".data d time\n0\n1n\n1n\n.enddata\n.tran data=d",
             "error: `.tran data=d`: the times do not go up"},
        },
        0);
    check_problem(
        {
            // `dc_data`: a column is never a source
            {".data d v1\n1\n.enddata\n.dc data=d", "warning: `.dc data=d`: `v1` is no parameter"},
            // `dc_data_temp_second`
            {".data d k temp\n1 50\n.enddata\n.dc data=d",
             "warning: `.dc data=d`: the column `temp` is not the first one"},
            // `tran_data_param`
            {".data d time k\n0 1\n1n 2\n.enddata\n.tran data=d",
             "warning: `.tran data=d`: HSPICE uses the first column alone"},
            {".data d mer file='f' k=1\n.enddata\n.dc data=d",
             "warning: `.dc data=d`: the rows are in files, which are not read"},
        },
        1);
}

TEST(AnalysisPlan, TheTimesOfATran) {
    check({
        {".tran 1n 10n", "tran 1e-09..1e-08"},
        {".tran 1n 10n start=2n uic", "tran 1e-09..1e-08 from 2e-09 uic"},
        {".tran 1n 5n start=2n start=3n", "tran 1e-09..5e-09 from 3e-09"}, // tran_start_twice
        {".tran 1n 5n start=-1n", "tran 1e-09..5e-09"},          // tran_start_negative
        {".tran 1n 1n", "tran 1e-09..1e-09"},                    // tran_step_is_stop
        // Two numbers for each interval (tran_pairs, tran_pairs_start)
        {".tran 1n 4n 2n 10n", "tran 1e-09..4e-09 2e-09..1e-08"},
        {".tran 1n 4n 2n 10n start=2n", "tran 1e-09..4e-09 2e-09..1e-08 from 2e-09"},
        // An odd number after two intervals is the time where the run ends (tran_five, _inside)
        {".tran 1n 4n 2n 10n 3n", "tran 1e-09..3e-09"},
        {".tran 1n 4n 2n 10n 7n", "tran 1e-09..4e-09 2e-09..7e-09"},
        {".tran 1n 2n 2n 6n 1n 8n 5n", "tran 1e-09..2e-09 2e-09..5e-09"}, // tran_seven
        {".tran 1n 4n 2n 10n 12n", "tran 1e-09..4e-09 2e-09..1e-08"},     // tran_five_past
        {".tran 1n 4n 2n 10n 4n", "tran 1e-09..4e-09"},                   // tran_end_is_first
        {".tran 1n 4n 2n 10n 0", "tran 1e-09..0"},                        // tran_end_zero
        {".tran 1n 4n 2n 6n", "tran 1e-09..4e-09 2e-09..6e-09"},
        {".tran 1n 10n runlvl=(0 1 5n 5)", "tran 1e-09..1e-08"},
        {".tran 1n 4n foo=2n bar=10n", "tran 1e-09..4e-09 2e-09..1e-08"}, // tran_keys_pair
    });
    check_problem(
        {
            // rn_tran_three, tran_delmax_key: the third number is the start
            {".tran 1n 10n 4n", "warning: `.tran 1n 10n 4n`: HSPICE takes the third number"},
            {".tran 1n 10n delmax=0.5n", "warning: `.tran 1n 10n delmax=0.5n`: HSPICE takes the "},
            {".tran 1n 10n 4n 0.5n", "warning: `.tran 1n 10n 4n 0.5n`: HSPICE takes the third"},
            // tran_three_large, tran_start_equal_third
            {".tran 1n 5n 10n", "warning: `.tran 1n 5n 10n`: HSPICE ignores the third number"},
            {".tran 1n 5n 5n", "warning: `.tran 1n 5n 5n`: HSPICE ignores the third number"},
            {".tran 1n 5n 10n start=2n", "warning: `.tran 1n 5n 10n start=2n`: HSPICE ignores"},
            // tran_three_start_end: with `start=` the run ends there
            {".tran 1n 10n 4n start=2n", "warning: `.tran 1n 10n 4n start=2n`: HSPICE ends the r"},
            // tran_key_after_start: no number of the line
            {".tran 1n 5n start=2n delmax=0.5n",
             "warning: `.tran 1n 5n start=2n delmax=0.5n`: HSPICE ignores `delmax=` after"},
            // tran_end_start
            {".tran 1n 4n 2n 10n 3n start=5n",
             "warning: `.tran 1n 4n 2n 10n 3n start=5n`: the run ends at 3e-9, before its start"},
        },
        1);
    EXPECT_EQ(plans(build(".tran 1n 10n 4n")), std::vector<string>{"tran 1e-09..1e-08 from 4e-09"});
    EXPECT_EQ(plans(build(".tran 1n 10n 4n 0.5n")),
              std::vector<string>{"tran 1e-09..1e-08 from 4e-09"});
    EXPECT_EQ(plans(build(".tran 1n 5n 10n")), std::vector<string>{"tran 1e-09..5e-09"});
    EXPECT_EQ(plans(build(".tran 1n 10n 4n start=2n")),
              std::vector<string>{"tran 1e-09..4e-09 from 2e-09"});
}

// HSPICE stops at each of these lines
TEST(AnalysisPlan, NumbersThatHspiceRejects) {
    check_problem(
        {
            {".dc v1 0 nosuch 1", "error: `.dc v1 0 nosuch 1`: "},  // dc_undefined
            {".dc v1 0 1 0", "error: `.dc v1 0 1 0`: the step is 0"}, // dc_zero_step
            {".dc v1 1 1 0", "error: `.dc v1 1 1 0`: the step is 0"}, // dc_one_point_zero
            {".dc v1 lin 0 0 1", "error: `.dc v1 lin 0 0 1`: fewer than 1 point"}, // dc_lin_zero
            {".dc v1 oct 0 1 8", "error: `.dc v1 oct 0 1 8`: fewer than 1 point"}, // dc_oct_none
            {".ac dec 0 1k 1meg", "error: `.ac dec 0 1k 1meg`: fewer than 1 point"},
            {".dc v1 dec 1 0 1", "error: `.dc v1 dec 1 0 1`: `dec` needs a start above 0"},
            {".ac dec 1 0 1k", "error: `.ac dec 1 0 1k`: `dec` needs a start above 0"},
            {".dc v1 1 1 1 sweep monte=0", "error: `.dc v1 1 1 1 sweep monte=0`: no run"},
            {".tran 0 10n", "error: `.tran 0 10n`: the step 0 is not above 0"}, // tran_step_zero
            {".tran 1n -5n", "error: `.tran 1n -5n`: the interval ends at -5e-9"},
            {".tran 10n 1n", "error: `.tran 10n 1n`: the step 1e-8 is longer than"},
            {".tran 1.0000001n 1n", "error: `.tran 1.0000001n 1n`: the step"}, // tran_step_near
            {".tran 1n 4n 9n 10n", "error: `.tran 1n 4n 9n 10n`: the step 9e-9 is longer than"},
            {".tran 1n 4n 0 10n", "error: `.tran 1n 4n 0 10n`: the step 0 is not above 0"},
            {".tran 1n 5n 6n 2n", "error: `.tran 1n 5n 6n 2n`: the interval ends at 2e-9"},
            {".tran 1n 10n 4n 10n", "error: `.tran 1n 10n 4n 10n`: the interval ends at 1e-8"},
            {".tran 1n 10n 4n 0.5n start=2n", "error: `.tran 1n 10n 4n 0.5n start=2n`: the inter"},
            {".tran 1n 5n start=10n", "error: `.tran 1n 5n start=10n`: the start"},
            {".tran 1n 5n start=5n", "error: `.tran 1n 5n start=5n`: the start"},
            {".tran 1n 10n method=gear", "error: `.tran 1n 10n method=gear`: "}, // rn_tran_key
            // tran_key_undefined_after_start
            {".tran 1n 5n start=2n method=gear", "error: `.tran 1n 5n start=2n method=gear`: "},
            {".op foo", "error: `.op foo`: "},                      // op_word
        },
        0);
}

// HSPICE runs the sweep, and nothing changes: `dc_unknown`, `dc_resistor`, `dc_path_unknown`,
// `dc_temper`. It says nothing about the first two and the last.
TEST(AnalysisPlan, ANameThatNothingHas) {
    check_problem(
        {
            {".dc nosuch 0 1 1", "warning: `.dc nosuch 0 1 1`: `nosuch` is no V or I source"},
            {".dc r1 1 2 1", "warning: `.dc r1 1 2 1`: `r1` is no V or I source"},
            {".dc x1.v9 1 2 1", "warning: `.dc x1.v9 1 2 1`: `x1.v9` is no V or I source"},
            {".dc temper 25 75 50", "warning: `.dc temper 25 75 50`: `temper` is no"},
        },
        1);
    EXPECT_EQ(plans(build(".dc nosuch 0 1 1")), std::vector<string>{"dc param nosuch: 0 1"});
}

TEST(AnalysisPlan, OfTheWholeDeck) {
    // op_time, temp_two, temp_two_lines, temp_same_twice, op_two_lines
    // op_order, op_same, op_negative
    const Design design = build(".temp 75 'n*10'\n.temp 75 50\n.op 2n -1n 1n 2n\n.tran 1n 3n\n"
                                ".tran 2n 6n");
    EXPECT_EQ(design.circuit.temperatures, (std::vector<double>{75, 30, 50}));
    EXPECT_EQ(design.circuit.temperature, 75.0);
    EXPECT_EQ(plans(design), (std::vector<string>{"op 1e-09 2e-09", "tran 1e-09..3e-09",
                                                  "tran 2e-09..6e-09"}));
}

TEST(AnalysisPlan, OnlyTheFirstOpLineCounts) {
    const Design design = build(".op 1n\n.op 2n");
    EXPECT_EQ(plans(design), std::vector<string>{"op 1e-09"});
    EXPECT_EQ(problems(design), std::vector<string>{"warning: `.op 2n`: HSPICE uses the first "
                                                    "`.op` line, and ignores this one"});
}

// The lines of the branch that is taken count, in their places. Those of an `.alter` run
// are of that run.
TEST(AnalysisPlan, OfTheBranchThatIsTaken) {
    const Design design = build(".op\n.if (n==3)\n.dc v1 1 1 1\n.else\n.dc v1 2 2 1\n.endif\n"
                                ".ac lin 1 1 1\n.alter\n.tran 1n 1n");
    EXPECT_EQ(plans(design), (std::vector<string>{"op", "dc source v1: 1", "ac frequency: 1"}));
    // Without a `.temp` line: the temperature of the circuit
    EXPECT_EQ(design.circuit.temperatures, std::vector<double>{25});
}

// A sweep of many points takes no memory, and a count can pass any number
TEST(AnalysisPlan, ManyPoints) {
    const Design design = build(".dc v1 0 1 1e-12\n.dc v1 0 1 1e-300\n.dc v1 dec 1e30 1 10");
    ASSERT_EQ(design.circuit.analyses.size(), 3u);
    const Loop& loop = design.circuit.analyses[0].loops[0];
    EXPECT_EQ(loop.points, 1'000'000'000'001u);
    EXPECT_EQ(number(loop.value(500'000'000'000)), "0.5");
    EXPECT_EQ(design.circuit.analyses[1].loops[0].points, kCountOverflow);
}
