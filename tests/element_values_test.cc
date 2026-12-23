// The values of each kind of element line (`element_values`), the card of a
// line that is not a MOSFET (`CardFinder::line_card`), and what the choice of
// a MOSFET's model looked at (`Selection`).
#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "elab/element_values.h"
#include "elab/source_t0.h"
#include "hier/walk.h"
#include "models/selection.h"
#include "spice/levels.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "temp_folder.h"
#include "text/chars.h"

using namespace spice;

namespace {

using Shown = std::vector<std::string>;

// A netlist with what a reader of its top level needs. (It points into the
// deck.)
struct Read {
    Deck deck;
    Netlist netlist;
    std::unique_ptr<TopLevel> top;
    std::unique_ptr<Selector> selector;
    InstancePath path;
    CardFinder cards;

    const ElementLine& line(std::string_view name) const {
        for (const ElementLine& line : netlist.top.elements) {
            if (equals_ignore_case(line.name(), name)) return line;
        }
        ADD_FAILURE() << "no line " << name;
        return netlist.top.elements.front();
    }

    ElementValues values(std::string_view name) {
        ElementValues out;
        element_values(line(name), path, cards, *selector, out);
        return out;
    }

    // `name text` for a value by place, `name=text` for a key,
    // `name(text)` for an argument.
    Shown shown(std::string_view name) {
        const ElementLine& at = line(name);
        Shown out;
        for (const ElementValue& v : values(name).values) {
            std::string text(at.text(v.text));
            std::string value(v.name);
            switch (v.form) {
            case ElementValue::Form::Place: value += " " + text; break;
            case ElementValue::Form::Key: value += "=" + text; break;
            case ElementValue::Form::Argument: value += "(" + text + ")"; break;
            case ElementValue::Form::ArgumentKey: value += "(=" + text + ")"; break;
            }
            out.push_back(value);
        }
        return out;
    }

    // The card `name` for the line `of`
    LineCard card(std::string_view of, std::string_view name) {
        return cards.line_card(path, line(of), name);
    }
};

// The top level of the netlist `text` (a title line is added)
std::unique_ptr<Read> read(const std::string& text) {
    TempFolder folder;
    auto r = std::make_unique<Read>();
    r->deck = parse_deck({folder.write("deck.sp", "* test\n" + text).string()});
    r->netlist = build_netlist(r->deck);
    r->top = std::make_unique<TopLevel>(top_level(r->netlist));
    r->selector = std::make_unique<Selector>(r->netlist.top, r->top->active.branches);
    PathLevel level{&r->top->scope, &r->netlist.top, &r->top->active.branches};
    r->selector->enter(level);
    r->path.assign(1, level);
    return r;
}

} // namespace

TEST(ElementValues, RclLine) {
    auto r = read(".model rmod r\n.param rval=1k\n"
                  "R1 a b rmod 2k 0.1 0.2 m=2 tc1=3 M=4\n"
                  "R2 a b rval 0.004\n"
                  "L1 a b 1n lmod\n"
                  "C1 a b c=1p\n");
    EXPECT_EQ(r->values("R1").model, "rmod");
    // a key once, its last value (deck `elem_dup_kw`)
    EXPECT_EQ(r->shown("R1"), (Shown{"r 2k", "tc1 0.1", "tc2 0.2", "tc1=3", "M=4"}));
    // without a card `rval`, the word is the value (deck `rcl_param_tc`)
    EXPECT_TRUE(r->values("R2").model.empty());
    EXPECT_EQ(r->shown("R2"), (Shown{"r rval", "tc1 0.004"}));
    EXPECT_EQ(r->values("L1").model, "lmod");
    EXPECT_EQ(r->shown("L1"), (Shown{"l 1n"}));
    EXPECT_EQ(r->shown("C1"), (Shown{"c 1p"}));
    EXPECT_EQ(r->values("R1").values[0].value.number, 2000.0);
}

// The numbers after the value have fixed places: TC1, TC2 and the scale, then M on an R line, IC
// and M on a C line, IC on an L line (decks `r_*`, `card_*` and `l_*` of tests/hspice).
TEST(ElementValues, NumbersAfterTheValue) {
    auto r = read(".param k=2m rval=1k\n.model rmod r\n"
                  "R1 a b 1k 1 2 3 4 5\nC1 a b 1p 1 2 3 4 5 6\nL1 a b 1n 1 2 3 4 5\n"
                  "R2 a b rmod rval k k*2 'k' 4mx scale=7\n" // a name, expressions, a unit
                  "R3 a b 1kohm 4mx\n"
                  "R4 a b 2rmod -k\n"
                  "L2 a b 1n k\n");
    EXPECT_EQ(r->shown("R1"), (Shown{"r 1k", "tc1 1", "tc2 2", "scale 3", "m 4"}));
    EXPECT_EQ(r->shown("C1"), (Shown{"c 1p", "tc1 1", "tc2 2", "scale 3", "ic 4", "m 5"}));
    EXPECT_EQ(r->shown("L1"), (Shown{"l 1n", "tc1 1", "tc2 2", "scale 3", "ic 4"}));
    EXPECT_EQ(r->shown("R2"),
              (Shown{"r rval", "tc1 k", "tc2 k*2", "scale k", "m 4mx", "scale=7"}));
    EXPECT_EQ(r->shown("R3"), (Shown{"r 1kohm", "tc1 4mx"}));
    EXPECT_EQ(r->shown("R4"), (Shown{"r 2rmod", "tc1 -k"}));
    EXPECT_EQ(r->shown("L2"), (Shown{"l 1n", "tc1 k"})); // (`l_name_name`)
}

// A word that is the name of a card is that model, also when it reads as an expression
// (`r_model_*` of tests/hspice). In quotes it is an expression.
TEST(ElementValues, ACardWhoseNameIsAnExpression) {
    auto r = read(".param k=1001\n.model k-1 r\n.model r*2 r\n.model c+ c\n.model r#1 r\n"
                  "R1 a b k-1 2k\nR2 a b r*2 w=1u\nR3 a b k-2 1m\nR4 a b 'k-1' 1m\n"
                  "C1 a b c+ 1p\nR5 a b r#1 2k 'k'\n");
    EXPECT_EQ(r->values("R1").model, "k-1");
    EXPECT_EQ(r->shown("R1"), (Shown{"r 2k"}));
    EXPECT_EQ(r->values("R2").model, "r*2");
    EXPECT_EQ(r->values("R3").model, "");
    EXPECT_EQ(r->shown("R3"), (Shown{"r k-2", "tc1 1m"}));
    EXPECT_EQ(r->shown("R4"), (Shown{"r k-1", "tc1 1m"}));
    EXPECT_EQ(r->values("C1").model, "c+");
    // a character that no expression has
    EXPECT_EQ(r->values("R5").model, "r#1");
    EXPECT_EQ(r->shown("R5"), (Shown{"r 2k", "tc1 k"}));
}

// A value, then the name of a card: HSPICE reads an R value as a third node
// (deck `res_name_model`) and does not read a C value (`cap_name_model`); an
// inductor reads its model there (`ind_name_model`).
TEST(ElementValues, ValueBeforeTheModel) {
    auto r = read(".model rmod r\n.model cmod c\n.model lmod l\n.param rval=1k tc=1m\n"
                  "R1 a b rval rmod\n"
                  "C1 a b cval cmod\n"
                  "L1 a b lval lmod\n"
                  "R3 a b rval tc\n");
    const ElementValues r1 = r->values("R1");
    EXPECT_EQ(r1.model, "rmod");
    EXPECT_EQ(r->line("R1").text(r1.rcl.value.text()), "rval");
    EXPECT_TRUE(r->shown("R1").empty());
    EXPECT_EQ(r->values("C1").model, "cmod");
    EXPECT_TRUE(r->shown("C1").empty());
    const ElementValues l1 = r->values("L1");
    EXPECT_EQ(l1.model, "lmod");
    EXPECT_FALSE(l1.rcl.model_after_value);
    EXPECT_EQ(r->shown("L1"), (Shown{"l lval"}));
    // no card: a value, then TC1 (deck `rcl_param_tc`)
    EXPECT_FALSE(r->values("R3").rcl.model_after_value);
    EXPECT_EQ(r->shown("R3"), (Shown{"r rval", "tc1 tc"}));
}

// A word that is no card and no parameter is a model whose card is missing: a
// deck without its PDK. (HSPICE rejects the line: deck `unquoted_space`.)
TEST(ElementValues, AWordThatIsNotDefined) {
    auto r = read(".param rval=1k\n.model rmod r\n"
                  "R1 a b rppoly w=1u l=2u\n"
                  "R2 a b rppoly 1k 0.004\n"
                  "R3 a b rppoly r=2k\n"
                  "C1 a b cmim 1p\n"
                  "L1 a b lval lspiral\n"
                  "R4 a b rppoly rmod\n"
                  "R5 a b 'rppoly'\n");
    for (const char* name : {"R1", "R2", "R3"}) {
        EXPECT_EQ(r->values(name).model, "rppoly") << name;
        EXPECT_TRUE(r->values(name).rcl.model_undefined) << name;
    }
    EXPECT_EQ(r->shown("R1"), (Shown{"w=1u", "l=2u"}));
    EXPECT_EQ(r->shown("R2"), (Shown{"r 1k", "tc1 0.004"}));
    EXPECT_EQ(r->shown("R3"), (Shown{"r 2k"}));
    EXPECT_EQ(r->values("C1").model, "cmim");
    EXPECT_EQ(r->shown("C1"), (Shown{"c 1p"}));
    // Of two such words the second is the model, and a card is one before them
    EXPECT_EQ(r->values("L1").model, "lspiral");
    EXPECT_EQ(r->shown("L1"), (Shown{"l lval"}));
    EXPECT_EQ(r->values("R4").model, "rmod");
    EXPECT_FALSE(r->values("R4").rcl.model_undefined);
    // An expression is no name
    EXPECT_EQ(r->values("R5").model, "");
}

// Only a word can name a card: the value of a key and a text in quotes are
// expressions
TEST(ElementValues, AParameterWithTheNameOfACard) {
    auto r = read(".param rx=2k\n.model rx r\n"
                  "R1 a b rx\n"
                  "R2 a b r=rx tc1=0.1\n"
                  "R3 a b 'rx'\n"
                  "R4 a b rx r=rx\n");
    EXPECT_EQ(r->values("R1").model, "rx");
    EXPECT_TRUE(r->shown("R1").empty());
    for (const char* name : {"R2", "R3"}) EXPECT_EQ(r->values(name).model, "") << name;
    EXPECT_EQ(r->shown("R2"), (Shown{"r rx", "tc1=0.1"}));
    EXPECT_EQ(r->shown("R3"), (Shown{"r rx"}));
    EXPECT_EQ(r->values("R4").model, "rx");
    EXPECT_EQ(r->shown("R4"), (Shown{"r rx"}));
}

TEST(ElementValues, TheNumbersAfterAnRclValue) {
    auto r = read("L1 a b 1n .5\n"
                  "R1 a b \"2k\" 0.004\n"
                  "R2 a b '2k' \"0.004\"\n"
                  "R3 a b 1k .004 -1e-6\n");
    EXPECT_EQ(r->shown("L1"), (Shown{"l 1n", "tc1 .5"}));
    EXPECT_EQ(r->shown("R1"), (Shown{"r 2k", "tc1 0.004"}));
    EXPECT_EQ(r->shown("R2"), (Shown{"r 2k", "tc1 0.004"}));
    EXPECT_EQ(r->shown("R3"), (Shown{"r 1k", "tc1 .004", "tc2 -1e-6"}));
}

TEST(ElementValues, SourceLine) {
    auto r = read("V1 a 0 DC 1 AC 2 90 PULSE(0 1 0 1n 1n 5n 10n) m=3\n"
                  "I1 a 0 'x*2'\n");
    ElementValues v = r->values("V1");
    EXPECT_EQ(r->line("V1").text(v.function), "PULSE");
    EXPECT_EQ(r->line("V1").text(v.function_text), "0 1 0 1n 1n 5n 10n");
    EXPECT_EQ(r->shown("V1"),
              (Shown{"dc 1", "ac 2", "acphase 90", "PULSE(0)", "PULSE(1)", "PULSE(0)",
                     "PULSE(1n)", "PULSE(1n)", "PULSE(5n)", "PULSE(10n)", "m=3"}));
    EXPECT_EQ(r->shown("I1"), (Shown{"dc x*2"}));
    EXPECT_FALSE(r->values("I1").values[0].value.is_number);
}

// The DC value of a source with none is its function at t=0 (decks `src_forms`,
// `src_fn_nodc`, `src_sin_t0`, `src_delay_scale`, `v_cos_phase`, `v_pl_*`,
// `v_pwlz_*`).
TEST(SourceT0, ValueOfTheFunctionAtT0) {
    auto r = read(".param amp=2\n"
                  "V1 a 0 PULSE(0.5 1 0 1n 1n 5n 10n)\n"
                  "V2 a 0 SIN(0.2 'amp' 1meg 0 0 30)\n"
                  "V3 a 0 SIN(0.2 1 1meg)\n"
                  "V4 a 0 PWL(0 0 1n 1 td=-0.5n)\n"
                  "V5 a 0 PWL(1n 0.3 2n 1)\n"
                  "V6 a 0 PWL(0 1 0 2 1n 3)\n"
                  "V7 a 0 EXP(0.7 1 0 1n)\n"
                  "V8 a 0 AM(1 0 1k 1meg 0)\n"
                  "V9 a 0 PULSE()\n"
                  "V10 a 0 PU 0.6 1 0 1n\n"
                  "V11 a 0 COS(0.5 'amp' 1meg)\n"
                  "V12 a 0 COS(0.5 1 1meg 0 0 60)\n"
                  "V13 a 0 PL(1 0 3 2n) td=-1n\n"
                  "V14 a 0 PWLZ(0 1 1n z 2n 0) td=-1n\n"
                  "V15 a 0 PWLZ(0 Z 1n 1)\n"
                  "I1 a 0 PULSE(nothere 1)\n");
    auto at_t0 = [&](std::string_view name) {
        auto eval = [&](ValueRef value) { return r->top->scope.eval(value); };
        return source_value_at_t0(r->line(name), eval);
    };
    auto value = [&](std::string_view name) {
        const SourceT0 t0 = at_t0(name);
        EXPECT_EQ(t0.status, SourceT0::Status::Value) << name;
        return t0.value;
    };
    EXPECT_EQ(value("V1"), 0.5);
    EXPECT_NEAR(value("V2"), 0.2 + 2 * 0.5, 1e-12); // sin(30 degrees)
    EXPECT_EQ(value("V3"), 0.2);
    EXPECT_NEAR(value("V4"), 0.5, 1e-12); // at t = 0.5n
    EXPECT_EQ(value("V5"), 0.3);          // before the first point
    EXPECT_EQ(value("V6"), 1.0);          // the first of two points at t = 0
    EXPECT_EQ(value("V7"), 0.7);
    EXPECT_EQ(value("V8"), 0.0);
    EXPECT_EQ(value("V10"), 0.6);
    EXPECT_EQ(value("V11"), 2.5);
    EXPECT_NEAR(value("V12"), 1.0, 1e-12); // cos(60 degrees)
    EXPECT_NEAR(value("V13"), 2.0, 1e-12); // each value comes before its time
    EXPECT_EQ(value("V14"), 1.0);          // not connected: the value before it
    EXPECT_EQ(value("V15"), 0.0);
    EXPECT_EQ(at_t0("V9").status, SourceT0::Status::TooFewArguments);
    const SourceT0 failed = at_t0("I1");
    EXPECT_EQ(failed.status, SourceT0::Status::Failed);
    EXPECT_EQ(failed.error.kind, EvalError::Kind::Undefined);
}

TEST(ElementValues, MosfetLine) {
    auto r = read(".model nch nmos\n"
                  "M1 d g s b nch 2u 1u 3p ad=4p\n"
                  "M2 d g s nch 1u 2u\n");
    EXPECT_EQ(r->values("M1").model, "nch");
    EXPECT_EQ(r->shown("M1"), (Shown{"l 2u", "w 1u", "ad 3p", "ad=4p"}));
    // the fourth word names a card: the line has three nodes
    EXPECT_EQ(r->values("M2").model, "nch");
    EXPECT_EQ(r->shown("M2"), (Shown{"l 1u", "w 2u"}));

    // `.option wl`: W first
    r = read(".option wl\n.model nch nmos\nM1 d g s b nch 2u 1u\n");
    EXPECT_EQ(r->shown("M1"), (Shown{"w 2u", "l 1u"}));
}

TEST(ElementValues, OtherKinds) {
    auto r = read("D1 a b dmod 2 3 m=2\n"
                  "Q1 c b e qmod 2 m=3\n"
                  "X1 a b sub w=1 m=2\n"
                  "E1 o 0 a b 2\n"
                  "E2 o 0 POLY(1) a 0 0 1\n"
                  "G1 o 0 PWL(1) a 0 0,0 1,1m\n"
                  "E3 o 0 VOL='v(a)*2'\n"
                  "F1 o 0 vsense 2\n"
                  "K1 L1 L2 0.9\n");
    EXPECT_EQ(r->values("D1").model, "dmod");
    EXPECT_EQ(r->shown("D1"), (Shown{"area 2", "pj 3", "m=2"}));
    EXPECT_EQ(r->values("Q1").model, "qmod");
    EXPECT_EQ(r->shown("Q1"), (Shown{"area 2", "m=3"}));
    EXPECT_EQ(r->shown("X1"), (Shown{"w=1", "m=2"}));

    using Form = ControlledSourceDevice::Form;
    ElementValues e1 = r->values("E1");
    EXPECT_EQ(e1.form, Form::Linear);
    ASSERT_EQ(e1.controls.size(), 2u);
    EXPECT_EQ(r->line("E1").text(e1.controls[0]), "a");
    EXPECT_EQ(r->line("E1").text(e1.controls[1]), "b");
    EXPECT_EQ(r->shown("E1"), (Shown{"gain 2"}));
    EXPECT_EQ(r->values("E2").form, Form::Poly);
    EXPECT_EQ(r->shown("E2"), (Shown{"coefficient 0", "coefficient 1"}));
    EXPECT_EQ(r->values("G1").form, Form::Pwl);
    EXPECT_EQ(r->shown("G1"), (Shown{"point 0", "point 0", "point 1", "point 1m"}));
    EXPECT_EQ(r->values("E3").form, Form::Behavioral);
    EXPECT_TRUE(r->values("E3").controls.empty());
    EXPECT_EQ(r->shown("E3"), (Shown{"VOL=v(a)*2"}));
    ElementValues f1 = r->values("F1");
    ASSERT_EQ(f1.controls.size(), 1u);
    EXPECT_EQ(r->line("F1").text(f1.controls[0]), "vsense");
    EXPECT_EQ(r->shown("F1"), (Shown{"gain 2"}));
    ElementValues k1 = r->values("K1");
    ASSERT_EQ(k1.controls.size(), 2u);
    EXPECT_EQ(r->line("K1").text(k1.controls[1]), "L2");
    EXPECT_EQ(r->shown("K1"), (Shown{"k 0.9"}));
}

TEST(LineCard, TheNearestCardOfTheTypeOfTheLine) {
    auto r = read(".model rmod r\n.model dmod npn\n.model q1 pnp\n.model wm w\n.model um u\n"
                  "R1 a b rmod\nC1 a b 1p\nD1 a b dmod\nQ1 a b c q1\nT1 a 0 b 0 um\n"
                  "W1 a 0 b 0 n=1 umodel=um\nW2 a 0 b 0 n=1 rlgcmodel=wm\n");
    LineCard found = r->card("R1", "RMOD");
    EXPECT_EQ(found.status, LineCard::Status::Found);
    ASSERT_NE(found.card, nullptr);
    EXPECT_EQ(found.card->text((*found.card)->name), "rmod");
    EXPECT_EQ(found.level, 0u);
    EXPECT_EQ(r->card("Q1", "q1").status, LineCard::Status::Found);
    LineCard wrong = r->card("D1", "dmod");
    EXPECT_EQ(wrong.status, LineCard::Status::WrongType);
    EXPECT_NE(wrong.card, nullptr);
    EXPECT_EQ(r->card("C1", "rmod").status, LineCard::Status::WrongType);
    EXPECT_EQ(r->card("D1", "nosuch").status, LineCard::Status::NoCard);
    // the key of a W line tells the type (decks `wline_type_wrong*`)
    EXPECT_EQ(r->card("T1", "um").status, LineCard::Status::Found);
    EXPECT_EQ(r->card("W1", "um").status, LineCard::Status::Found);
    EXPECT_EQ(r->card("W1", "wm").status, LineCard::Status::WrongType);
    EXPECT_EQ(r->card("W2", "wm").status, LineCard::Status::Found);
    EXPECT_EQ(r->card("W2", "um").status, LineCard::Status::WrongType);
}

TEST(Selection, TheBinsPassedAndTheRangesCompared) {
    auto r = read(".model nch.1 nmos lmin=0.1u lmax=1u wmin=0.1u wmax=10u\n"
                  ".model nch.2 nmos lmin=1u lmax=10u wmin=0.1u wmax=10u\n"
                  ".model pch pmos\n"
                  "M1 d g 0 0 nch l=2u w=4u nf=2\n"
                  "M2 d g 0 0 nch l=0.5u w=1u\n"
                  "M3 d g 0 0 pch l=0.5u w=1u\n");
    auto choose = [&](const char* name, Selection& out) {
        MosLine mos = r->selector->read(r->line(name), r->path);
        SelectError error;
        EXPECT_TRUE(r->selector->select(mos, r->path, out, error));
        return r->selector->ranges(mos, r->path, out);
    };
    Selection m1;
    std::vector<BinRange> ranges = choose("M1", m1);
    EXPECT_EQ(m1.model_name(), "nch.2");
    EXPECT_TRUE(m1.binned);
    EXPECT_EQ(m1.bins_passed, 1u);
    ASSERT_EQ(ranges.size(), 2u);
    EXPECT_EQ(ranges[0].name, "l");
    EXPECT_DOUBLE_EQ(ranges[0].value, 2e-6);
    EXPECT_DOUBLE_EQ(ranges[0].min, 1e-6);
    EXPECT_DOUBLE_EQ(ranges[0].max, 10e-6);
    // the bins compare the width of one finger
    EXPECT_EQ(ranges[1].name, "w");
    EXPECT_DOUBLE_EQ(ranges[1].value, 2e-6);

    Selection m2;
    EXPECT_EQ(choose("M2", m2).size(), 2u);
    EXPECT_EQ(m2.model_name(), "nch.1");
    EXPECT_EQ(m2.bins_passed, 0u);
    // a model of the name: no range
    Selection m3;
    EXPECT_TRUE(choose("M3", m3).empty());
    EXPECT_EQ(m3.model_name(), "pch");
    EXPECT_FALSE(m3.binned);
}

TEST(Selection, BinsOfALevelBelowArePassed) {
    auto r = read(".model nch.1 nmos lmin=1u lmax=10u wmin=0.1u wmax=10u\n"
                  ".subckt cell d\n"
                  ".model nch.1 nmos lmin=0.1u lmax=0.2u wmin=0.1u wmax=10u\n"
                  ".model nch.2 nmos lmin=0.2u lmax=0.3u wmin=0.1u wmax=10u\n"
                  "M1 d d 0 0 nch l=2u w=1u\n"
                  ".ends\n"
                  "X1 a cell\n");
    // The choice for the MOSFET that a walk reads
    struct Choice : HierarchyWalk {
        using HierarchyWalk::HierarchyWalk;
        void element(const ElementLine& line) override {
            SelectError error;
            EXPECT_TRUE(selector().select(selector().read(line, path()), path(), chosen, error));
        }
        Selection chosen;
    };
    Choice walk(r->netlist);
    walk.run(nullptr);
    ASSERT_NE(walk.chosen.model, nullptr);
    EXPECT_EQ(walk.chosen.level, 0u);
    EXPECT_EQ(walk.chosen.bins_passed, 2u);
}
