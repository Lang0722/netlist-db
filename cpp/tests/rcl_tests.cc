// Tests of the reading of the words after the nodes of an R, C or L line
// (`query/rcl.h`), on small decks written here: one test for each form
// that the reading tells apart. The forms were measured on HSPICE; the
// golden cases that the messages name hold the decks.
#include <filesystem>
#include <fstream>
#include <string>

#include "check.h"
#include "query/load.h"
#include "query/rcl.h"
#include "query/show.h"

namespace {

namespace fs = std::filesystem;
using namespace spice::query;
using std::string;

// Loads the deck of `lines` after a title line
Database load_lines(const string& lines) {
    const fs::path dir = fs::temp_directory_path() / "spice_rcl_tests";
    fs::remove_all(dir);
    fs::create_directories(dir);
    LoadOptions options;
    options.path = (dir / "main.sp").string();
    std::ofstream(options.path, std::ios::binary) << "* rcl\n" << lines << ".end\n";
    Database db;
    LoadError error;
    CHECK(load(options, db, error));
    fs::remove_all(dir);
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

void test_a_value_and_its_keys() {
    CHECK(reading("R1 a 0 2k\n") == "model=- r=2k");
    CHECK(reading("R1 a 0 r=2k tc1=0.01\n") == "model=- r=2k tc1=0.01");
    CHECK(reading("C1 a 0 1p\n") == "model=- c=1p");
    // the value has a fixed name, however the deck spells it
    CHECK(reading("R1 a 0 R=2k\n") == "model=- r=2k");
}

void test_a_word_is_a_model_only_with_a_visible_card() {
    const string card = ".model rmod r\n";
    CHECK(reading("R1 a 0 rmod 2k\n" + card) == "model=rmod r=2k");
    // one bare name of a visible card: the value is the card's
    CHECK(reading("R1 a 0 rmod\n" + card) == "model=rmod r=none");
    // with no card, the name is the value and the numbers after it TC1, TC2
    CHECK(reading("R1 a 0 rval 0.004\n.param rval=1k\n") == "model=- r=word:rval tc1=0.004");
    CHECK(reading("R1 a 0 rval 0.004 1e-5\n.param rval=1k\n") ==
          "model=- r=word:rval tc1=0.004 tc2=1e-5");
    // a `tc1=` wins over the number in its place, and the number after it
    // is read again from the line
    CHECK(reading("R1 a 0 rval 0.004 1e-5 tc1=0.5\n.param rval=1k\n") ==
          "model=- r=word:rval tc1=0.5 tc2=word:1e-5");
}

void test_the_caveats_name_the_card() {
    Database db = load_lines("R1 a 0 rmod 2k\n.model rmod r\n.alter\n.model rmod r tc1=1\n");
    RclReading reading = read_rcl(db, ElemAt{kRoot, 0});
    CHECK(reading.items.size() == 1 && reading.items[0].caveats.size() == 1);
    const string caveat = reading.items.empty() ? "" : reading.items[0].caveats.at(0);
    CHECK(has(caveat, "the element has the model `rmod` (`.model` at "));
    CHECK(has(caveat, "main.sp:3)"));
    CHECK(has(caveat, "`.alter #1` at "));

    db = load_lines("L1 a b 1n lmod\n");
    reading = read_rcl(db, ElemAt{kRoot, 0});
    CHECK(reading_of(db, 0) == "model=lmod l=1n");
    CHECK(reading.caveats.size() == 1 &&
          reading.caveats[0] == "no `.model lmod` card is visible from the line");
}

void test_a_value_then_a_model_name() {
    const string card = ".model rmod r\n.model cmod c\n.param rval=1k cval=1p\n";
    // HSPICE rejects the R line, and reads a capacitance of 0 on the C line
    Database db = load_lines("R1 1 0 rval rmod\nC1 1 0 cval cmod\n" + card);
    RclReading r = read_rcl(db, ElemAt{kRoot, 0});
    CHECK(reading_of(db, 0) == "model=rmod r=none");
    CHECK(has(r.rejected, "HSPICE reads `rval` as a third node and rejects the deck"));
    RclReading c = read_rcl(db, ElemAt{kRoot, 1});
    CHECK(reading_of(db, 1) == "model=cmod c=none");
    CHECK(c.rejected.empty());
    CHECK(c.items.size() == 1 && has(c.items[0].text, "it uses a capacitance of 0 and warns"));
    // an L line reads a name, then a model
    CHECK(reading("L1 a b lval lmod\n.param lval=1n\n.model lmod l level=3\n") ==
          "model=lmod l=word:lval");
    // a model word that the deck has nowhere else is no name of the deck
    CHECK(reading("L1 a b lval lmod\n.param lval=1n\n") == "model=- l=word:lval");
}

void test_a_name_before_the_key() {
    // HSPICE uses the name, and not the `r=` after it
    CHECK(reading("r6 6 0 rval r=5k\n.param rval=2k\n") == "model=- r=word:rval");
    CHECK(reading("r8 8 0 rval 0.004 r=5k\n.param rval=2k\n") ==
          "model=- r=word:rval tc1=word:0.004");
    // and a quoted expression in the place of the value
    CHECK(reading("R1 a b 'rval*2' r=5k\n.param rval=2k\n") == "model=- r=word:rval*2");
    // a number there gives the `r=` value
    CHECK(reading("R1 a b 2k r=5k\n") == "model=- r=5k");
    // an L line can have its model after the name
    CHECK(reading("L1 a b lval lmod l=5n\n.param lval=1n\n.model lmod l level=3\n") ==
          "model=lmod l=word:lval");
}

void test_a_line_with_no_value() {
    Database db = load_lines("R1 a 0 tc1=0.01\n");
    RclReading reading = read_rcl(db, ElemAt{kRoot, 0});
    CHECK(reading_of(db, 0) == "model=- r=none tc1=0.01");
    CHECK(!reading.items.empty() && reading.items[0].text == "the line has no value");

    std::vector<string> why;
    std::vector<NameText> shown = shown_params(db, reading, why);
    CHECK(shown.size() == 1 && shown[0].name == "tc1" && shown[0].text == "0.01");
    CHECK(why.size() == 1 && why[0] == "the line has no value");
}

void test_the_nearest_card_is_the_visible_one() {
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
    CHECK(db.names.find("rmod", rmod) && db.names.find("inner", inner));
    CHECK(db.names.find("late", late));
    CHECK(db.names.find("cell", cell_name) && db.names.find("deep", deep_name));
    DefId cell = db.def_named(kRoot, cell_name);
    DefId deep = db.def_named(cell, deep_name);
    CHECK(cell != kNoDef && deep != kNoDef);

    const ModelDef* top = visible_model(db, kRoot, rmod);
    const ModelDef* in_cell = visible_model(db, cell, rmod);
    CHECK(top != nullptr && in_cell != nullptr && top != in_cell);
    CHECK(top != nullptr && top->loc.line == 2);
    CHECK(in_cell != nullptr && in_cell->loc.line == 4);
    // a definition sees the cards of the definitions around it, and not
    // those inside it or of an `.alter` block
    CHECK(visible_model(db, deep, rmod) == in_cell);
    CHECK(visible_model(db, cell, inner) == nullptr);
    CHECK(visible_model(db, deep, inner) != nullptr);
    CHECK(visible_model(db, kRoot, late) == nullptr);

    // `inner` names no card that `cell` sees: it is the value
    CHECK(reading_of(db, 1, cell) == "model=- r=word:inner tc1=2k");
    CHECK(elem_model(db, cell, 1) == kNoSym);
    CHECK(elem_model(db, cell, 0) == rmod);
    // the model word of another type is its model
    Sym nch;
    CHECK(db.names.find("nch", nch) && elem_model(db, kRoot, 1) == nch);
}

} // namespace

int main() {
    test_a_value_and_its_keys();
    test_a_word_is_a_model_only_with_a_visible_card();
    test_the_caveats_name_the_card();
    test_a_value_then_a_model_name();
    test_a_name_before_the_key();
    test_a_line_with_no_value();
    test_the_nearest_card_is_the_visible_one();
    return test_result("rcl tests");
}
