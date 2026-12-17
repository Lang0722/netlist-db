// The reading of the words after the nodes of an R, C or L line
// (`query/rcl.h`): one test for each form that the reading tells apart.
// The forms were measured on HSPICE; the messages name the golden cases.
#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "query/old/load.h"
#include "query/old/rcl.h"
#include "query/old/show.h"
#include "temp_folder.h"

namespace {

using namespace spice::query;
using namespace spice::query::old;
using spice::Sym;
using std::string;

// The deck of `lines` after a title line
Database load_lines(const string& lines) {
    TempFolder folder;
    LoadOptions options;
    options.path = folder.write("main.sp", "* rcl\n" + lines + ".end\n").string();
    Database db;
    LoadError error;
    EXPECT_TRUE(load(options, db, error));
    return db;
}

bool has(const string& text, const string& part) { return text.find(part) != string::npos; }

// The reading of the element `index` of the definition `def` on one line:
// `model=rmod r=2k tc1=0.004`, where a value is the text of a parameter,
// `word:` and a word of the line, or `none` for a value with a reason.
string reading_of(const Database& db, std::uint32_t index, DefId def = kRoot) {
    RclReading reading = read_rcl(db, ElemAt{def, index});
    string text = "model=" + string(reading.model == kNoSym ? "-" : db.name(reading.model));
    for (const RclItem& item : reading.items) {
        text += " " + item.name + "=";
        switch (item.source) {
        case RclItem::Source::Param: text += param_shown(db, *item.param); break;
        case RclItem::Source::Word: text += "word:" + item.text; break;
        case RclItem::Source::Fail: text += "none"; break;
        }
    }
    return text;
}

// The reading of the first element of the deck of `lines`
string reading(const string& lines) { return reading_of(load_lines(lines), 0); }

} // namespace

TEST(Rcl, AValueAndItsKeys) {
    EXPECT_EQ(reading("R1 a 0 2k\n"), "model=- r=2k");
    EXPECT_EQ(reading("R1 a 0 r=2k tc1=0.01\n"), "model=- r=2k tc1=0.01");
    EXPECT_EQ(reading("C1 a 0 1p\n"), "model=- c=1p");
    // the value has a fixed name, however the deck spells it
    EXPECT_EQ(reading("R1 a 0 R=2k\n"), "model=- r=2k");
}

TEST(Rcl, AWordIsAModelOnlyWithAVisibleCard) {
    const string card = ".model rmod r\n";
    EXPECT_EQ(reading("R1 a 0 rmod 2k\n" + card), "model=rmod r=2k");
    // one bare name of a visible card: the value is the card's
    EXPECT_EQ(reading("R1 a 0 rmod\n" + card), "model=rmod r=none");
    // with no card, the name is the value and the numbers after it TC1, TC2
    EXPECT_EQ(reading("R1 a 0 rval 0.004\n.param rval=1k\n"), "model=- r=word:rval tc1=0.004");
    EXPECT_EQ(reading("R1 a 0 rval 0.004 1e-5\n.param rval=1k\n"),
              "model=- r=word:rval tc1=0.004 tc2=1e-5");
    // a `tc1=` wins over the number in its place, and the number after it
    // is read again from the line
    EXPECT_EQ(reading("R1 a 0 rval 0.004 1e-5 tc1=0.5\n.param rval=1k\n"),
              "model=- r=word:rval tc1=0.5 tc2=word:1e-5");
}

TEST(Rcl, TheCaveatsNameTheCard) {
    Database db = load_lines("R1 a 0 rmod 2k\n.model rmod r\n.alter\n.model rmod r tc1=1\n");
    RclReading reading = read_rcl(db, ElemAt{kRoot, 0});
    ASSERT_EQ(reading.items.size(), 1u);
    ASSERT_EQ(reading.items[0].caveats.size(), 1u);
    const string caveat = reading.items[0].caveats[0];
    EXPECT_TRUE(has(caveat, "the element has the model `rmod` (`.model` at "));
    EXPECT_TRUE(has(caveat, "main.sp:3)"));
    EXPECT_TRUE(has(caveat, "`.alter #1` at "));

    db = load_lines("L1 a b 1n lmod\n");
    reading = read_rcl(db, ElemAt{kRoot, 0});
    EXPECT_EQ(reading_of(db, 0), "model=lmod l=1n");
    ASSERT_EQ(reading.caveats.size(), 1u);
    EXPECT_EQ(reading.caveats[0], "no `.model lmod` card is visible from the line");
}

TEST(Rcl, AValueThenAModelName) {
    const string card = ".model rmod r\n.model cmod c\n.param rval=1k cval=1p\n";
    // HSPICE rejects the R line, and reads a capacitance of 0 on the C line
    Database db = load_lines("R1 1 0 rval rmod\nC1 1 0 cval cmod\n" + card);
    RclReading r = read_rcl(db, ElemAt{kRoot, 0});
    EXPECT_EQ(reading_of(db, 0), "model=rmod r=none");
    EXPECT_TRUE(has(r.rejected, "HSPICE reads `rval` as a third node and rejects the deck"));
    RclReading c = read_rcl(db, ElemAt{kRoot, 1});
    EXPECT_EQ(reading_of(db, 1), "model=cmod c=none");
    EXPECT_TRUE(c.rejected.empty());
    ASSERT_EQ(c.items.size(), 1u);
    EXPECT_TRUE(has(c.items[0].text, "it uses a capacitance of 0 and warns"));
    // an L line reads a name, then a model
    EXPECT_EQ(reading("L1 a b lval lmod\n.param lval=1n\n.model lmod l level=3\n"),
              "model=lmod l=word:lval");
    // a model word that the deck has nowhere else is no name of the deck
    EXPECT_EQ(reading("L1 a b lval lmod\n.param lval=1n\n"), "model=- l=word:lval");
}

TEST(Rcl, ANameBeforeTheKey) {
    // HSPICE uses the name, and not the `r=` after it
    EXPECT_EQ(reading("r6 6 0 rval r=5k\n.param rval=2k\n"), "model=- r=word:rval");
    EXPECT_EQ(reading("r8 8 0 rval 0.004 r=5k\n.param rval=2k\n"),
              "model=- r=word:rval tc1=word:0.004");
    // and a quoted expression in the place of the value
    EXPECT_EQ(reading("R1 a b 'rval*2' r=5k\n.param rval=2k\n"), "model=- r=word:rval*2");
    // a number there gives the `r=` value
    EXPECT_EQ(reading("R1 a b 2k r=5k\n"), "model=- r=5k");
    // an L line can have its model after the name
    EXPECT_EQ(reading("L1 a b lval lmod l=5n\n.param lval=1n\n.model lmod l level=3\n"),
              "model=lmod l=word:lval");
}

TEST(Rcl, ALineWithNoValue) {
    Database db = load_lines("R1 a 0 tc1=0.01\n");
    RclReading reading = read_rcl(db, ElemAt{kRoot, 0});
    EXPECT_EQ(reading_of(db, 0), "model=- r=none tc1=0.01");
    ASSERT_FALSE(reading.items.empty());
    EXPECT_EQ(reading.items[0].text, "the line has no value");

    std::vector<string> why;
    std::vector<NameText> shown = shown_params(db, reading, why);
    ASSERT_EQ(shown.size(), 1u);
    EXPECT_EQ(shown[0].name, "tc1");
    EXPECT_EQ(shown[0].text, "0.01");
    ASSERT_EQ(why.size(), 1u);
    EXPECT_EQ(why[0], "the line has no value");
}

TEST(Rcl, TheNearestCardIsTheVisibleOne) {
    Database db = load_lines(".model rmod r\n"
                             ".subckt cell a b\n"
                             ".model rmod r tc1=1\n"
                             "R1 a b rmod 2k\n"
                             "R2 a b inner 2k\n"
                             ".subckt deep a b\n"
                             ".model inner r\n"
                             "R1 a b rmod 2k\n"
                             ".ends\n"
                             ".ends\n"
                             "R1 a 0 rmod 2k\n"
                             "M1 d g s b nch w=1u l=1u\n"
                             ".alter\n"
                             ".model late r\n");
    Sym rmod, inner, late, cell_name, deep_name;
    EXPECT_TRUE(db.names.find("rmod", rmod));
    EXPECT_TRUE(db.names.find("inner", inner));
    EXPECT_TRUE(db.names.find("late", late));
    EXPECT_TRUE(db.names.find("cell", cell_name));
    EXPECT_TRUE(db.names.find("deep", deep_name));
    DefId cell = db.def_named(kRoot, cell_name);
    DefId deep = db.def_named(cell, deep_name);
    ASSERT_NE(cell, kNoDef);
    ASSERT_NE(deep, kNoDef);

    const ModelDef* top = visible_model(db, kRoot, rmod);
    const ModelDef* in_cell = visible_model(db, cell, rmod);
    ASSERT_NE(top, nullptr);
    ASSERT_NE(in_cell, nullptr);
    EXPECT_NE(top, in_cell);
    EXPECT_EQ(top->loc.line, 2u);
    EXPECT_EQ(in_cell->loc.line, 4u);
    // a definition sees the cards of the definitions around it, and not
    // those inside it or of an `.alter` block
    EXPECT_EQ(visible_model(db, deep, rmod), in_cell);
    EXPECT_EQ(visible_model(db, cell, inner), nullptr);
    EXPECT_NE(visible_model(db, deep, inner), nullptr);
    EXPECT_EQ(visible_model(db, kRoot, late), nullptr);

    // `inner` names no card that `cell` sees: it is the value
    EXPECT_EQ(reading_of(db, 1, cell), "model=- r=word:inner tc1=2k");
    EXPECT_EQ(elem_model(db, cell, 1), kNoSym);
    EXPECT_EQ(elem_model(db, cell, 0), rmod);
    // the model word of another type is its model
    Sym nch;
    EXPECT_TRUE(db.names.find("nch", nch));
    EXPECT_EQ(elem_model(db, kRoot, 1), nch);
}

