// The values of each kind of element line (`element_values`), the card of a
// line that is not a MOSFET (`CardFinder::line_card`), and what the choice of
// a MOSFET's model looked at (`Selection`).
#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "elab/element_values.h"
#include "spice/levels.h"
#include "spice/models.h"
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
            }
            out.push_back(value);
        }
        return out;
    }

    LineCard card(RecordKind kind, std::string_view name) {
        return cards.line_card(path, kind, name);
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

// The MOSFETs of a netlist, with their models. (They point into the deck.)
struct Rows {
    Deck deck;
    Netlist netlist;
    std::vector<MosfetRow> rows;
};

std::unique_ptr<Rows> rows(const std::string& text) {
    TempFolder folder;
    auto r = std::make_unique<Rows>();
    r->deck = parse_deck({folder.write("deck.sp", "* test\n" + text).string()});
    r->netlist = build_netlist(r->deck);
    for_each_mosfet_model(r->netlist, "", [&](const MosfetRow& row) { r->rows.push_back(row); });
    return r;
}

} // namespace

TEST(ElementValues, RclLine) {
    auto r = read(".model rmod r\n"
                  "R1 a b rmod 2k 0.1 0.2 m=2 tc1=3 M=4\n"
                  "R2 a b rval 0.004\n"
                  "L1 a b 1n lmod\n"
                  "C1 a b c=1p\n");
    EXPECT_EQ(r->values("R1").model, "rmod");
    // a key once, its last value (golden `elem_dup_kw`)
    EXPECT_EQ(r->shown("R1"), (Shown{"r 2k", "tc1 0.1", "tc2 0.2", "tc1=3", "M=4"}));
    // without a card `rval`, the word is the value (golden `rcl_param_tc`)
    EXPECT_TRUE(r->values("R2").model.empty());
    EXPECT_EQ(r->shown("R2"), (Shown{"r rval", "tc1 0.004"}));
    EXPECT_EQ(r->values("L1").model, "lmod");
    EXPECT_EQ(r->shown("L1"), (Shown{"l 1n"}));
    EXPECT_EQ(r->shown("C1"), (Shown{"c 1p"}));
    EXPECT_EQ(r->values("R1").values[0].value.number, 2000.0);
}

// A name in the value place, then a card: the model on an R line, which
// HSPICE rejects (golden `res_name_model`); on a C line, the TC1
TEST(ElementValues, ANameThenAModelName) {
    auto r = read(".model rmod r\n.model cmod c\n.param rval=1k cval=1p\n"
                  "R1 1 0 rval rmod\n"
                  "R2 1 0 rval 0.004\n"
                  "C1 1 0 cval cmod\n");
    ElementValues r1 = r->values("R1");
    EXPECT_TRUE(r1.name_then_model);
    EXPECT_EQ(r1.model, "rmod");
    EXPECT_EQ(r->shown("R1"), (Shown{"r rval"}));
    EXPECT_FALSE(r->values("R2").name_then_model);
    EXPECT_FALSE(r->values("C1").name_then_model);
    EXPECT_EQ(r->shown("C1"), (Shown{"c cval", "tc1 cmod"}));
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
    auto r = read(".model rmod r\n.model dmod npn\n.model q1 pnp\nR1 a b rmod\n");
    LineCard found = r->card(RecordKind::Resistor, "RMOD");
    EXPECT_EQ(found.status, LineCard::Status::Found);
    ASSERT_NE(found.card, nullptr);
    EXPECT_EQ(found.card->text((*found.card)->name), "rmod");
    EXPECT_EQ(found.level, 0u);
    EXPECT_EQ(r->card(RecordKind::Bjt, "q1").status, LineCard::Status::Found);
    LineCard wrong = r->card(RecordKind::Diode, "dmod");
    EXPECT_EQ(wrong.status, LineCard::Status::WrongType);
    EXPECT_NE(wrong.card, nullptr);
    EXPECT_EQ(r->card(RecordKind::Capacitor, "rmod").status, LineCard::Status::WrongType);
    EXPECT_EQ(r->card(RecordKind::Diode, "nosuch").status, LineCard::Status::NoCard);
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
    auto built = rows(".model nch.1 nmos lmin=1u lmax=10u wmin=0.1u wmax=10u\n"
                      ".subckt cell d\n"
                      ".model nch.1 nmos lmin=0.1u lmax=0.2u wmin=0.1u wmax=10u\n"
                      ".model nch.2 nmos lmin=0.2u lmax=0.3u wmin=0.1u wmax=10u\n"
                      "M1 d d 0 0 nch l=2u w=1u\n"
                      ".ends\n"
                      "X1 a cell\n");
    const std::vector<MosfetRow>& all = built->rows;
    ASSERT_EQ(all.size(), 1u);
    ASSERT_TRUE(all[0].ok);
    EXPECT_EQ(all[0].selection.level, 0u);
    EXPECT_EQ(all[0].selection.bins_passed, 2u);
}
