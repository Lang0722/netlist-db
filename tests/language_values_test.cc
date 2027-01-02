// What a language server shows with the values of a deck (src/language/):
// the hover over a name, the hints between the words of a document, and the
// number format of the values.
#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "language/deck.h"
#include "language/hints.h"
#include "language/hover.h"
#include "language/reader.h"
#include "language/values.h"
#include "test_kit.h"

using std::string;
using std::string_view;
using std::vector;
using test_kit::contains;

namespace language = spice::language;

namespace {

// The deck of a document written to a folder after a title line, with its
// facts computed. Its lines are counted from 1 after the title, as the
// written lines of the file.
struct Opened {
    TempFolder folder;
    std::unique_ptr<language::LanguageDeck> deck;

    explicit Opened(const string& text, bool evaluated = true) {
        language::DeckOptions options;
        options.path = folder.write("deck.sp", "* title\n" + text).string();
        deck = language::LanguageDeck::load(options);
        if (evaluated) deck->evaluate();
    }

    // The hover at the word `word` of line `line`, or "" for none
    language::Hover hover_at(std::uint32_t line, string_view word, bool wait = true,
                             std::uint32_t file = 0) const {
        deck->reader().begin_answer();
        string_view text = deck->document().files[file].text;
        std::size_t start = 0;
        for (std::uint32_t k = 0; k < line; ++k) start = text.find('\n', start) + 1;
        std::size_t column = text.find(word, start) - start;
        return language::hover({language::Place{deck.get(), file, 0}}, {line, column}, wait);
    }

    string hover(std::uint32_t line, string_view word) const {
        language::Hover found = hover_at(line, word);
        EXPECT_FALSE(found.waits.has_value());
        return found.text;
    }

    // The hints of the whole document, each as `line:column label`
    vector<string> value_hints() const {
        deck->reader().begin_answer();
        return shown(language::value_hints({{deck.get(), 0, 0}}, {0, 0}, {1000, 0}, true));
    }
    vector<string> pin_hints() const {
        deck->reader().begin_answer();
        return shown(language::pin_hints({deck.get(), 0, 0}, {0, 0}, {1000, 0}, true));
    }

    vector<string> shown(const language::Hints& found) const {
        EXPECT_FALSE(found.waits.has_value());
        vector<string> shown;
        const spice::editor::File& file = deck->document().files[0];
        for (const language::Hint& hint : found.hints) {
            spice::editor::TextPlace at = spice::editor::place_of(file, hint.offset);
            shown.push_back(std::to_string(at.line) + ":" + std::to_string(at.column) + " " +
                            hint.label);
        }
        return shown;
    }
};

} // namespace

TEST(LanguageValues, AValueIsWrittenWithItsScaleLetter) {
    struct Case {
        double value;
        const char* text;
    };
    const Case cases[] = {
        {2e-6, "2u"},
        {0.9, "900m"},
        {900.0, "900"},
        {1800.0, "1.8k"},
        {1234567.0, "1.23457meg"},
        {-4.7e-12, "-4.7p"},
        {1e-6, "1u"},
        {0.1 + 0.2, "300m"},
        {999.9999999, "1k"},
        {0.0, "0"},
        {1e-21, "1e-21"},
        {5e15, "5e15"},
    };
    for (const Case& c : cases) EXPECT_EQ(language::engineering(c.value), c.text) << c.value;
    EXPECT_EQ(language::shown(2e-6), "2u (2e-6)");
    EXPECT_EQ(language::shown(900.0), "900");
    EXPECT_EQ(language::shown(0.9), "900m (0.9)");
    EXPECT_EQ(language::shown(1800.0), "1.8k (1800)");
}

TEST(LanguageHover, AStatementIsShownWithItsPlusLines) {
    string text = "r1 a b 1\n.subckt inv a y\n+ vdd vss\n  + w=1\nm1 y a 0 0 n\n";
    EXPECT_EQ(language::statement_at(text, text.find("inv")),
              ".subckt inv a y\n+ vdd vss\n  + w=1");
    EXPECT_EQ(language::statement_at(text, 0), "r1 a b 1");
}

TEST(LanguageHover, APlusLineIsShownAfterTheFirstLineOfItsStatement) {
    string text = ".param a=1\n+ b=2\n* note\n\n+ c=3\n+ d=4\nr1 a b 1\n";
    EXPECT_EQ(language::statement_at(text, text.find("b=2")), ".param a=1\n+ b=2\n+ c=3\n+ d=4");
    EXPECT_EQ(language::statement_at(text, text.find("d=4")), ".param a=1\n+ \u2026\n+ d=4");
    // (a `+` line that continues nothing)
    EXPECT_EQ(language::statement_at("+ x=1\n", 2), "+ x=1");
}

// A parameter in a subckt has a value on each instance path that reaches it.
TEST(LanguageHover, AParameterHasTheValueOfEachInstance) {
    Opened d(".subckt cell a b k=1\n"
             ".param inner='k*2'\n"
             "r1 a b inner\n"
             ".ends\n"
             "x1 1 0 cell k=2\n"
             "x2 1 0 cell k=3\n");
    EXPECT_EQ(d.hover(2, "inner"),
              "parameter (deck.sp:3)\n\n```spice\n.param inner='k*2'\n```\n\n---\n\n"
              "**inner**\n"
              "- in `x1`: 4 \u2014 `k*2` at deck.sp:3\n"
              "- in `x2`: 6 \u2014 `k*2` at deck.sp:3");
}

// The values of an element on a path with `m` are those of one element, with
// the multiplier that HSPICE puts them in parallel by.
TEST(LanguageHover, AnElementGivesTheMultiplierOfItsPath) {
    Opened d(".subckt cell a b\n"
             "r1 a b 1k\n"
             ".ends\n"
             "x1 1 0 cell m=2\n");
    string text = d.hover(2, "r1");
    EXPECT_TRUE(contains(text, "**r1** in `x1` \u2014 resistor\n- `r` = 1k (1000)")) << text;
    EXPECT_TRUE(contains(text, "\n- on this path `m` = 2 (x1 m=2): HSPICE uses that many")) << text;
}

// The name of an instance can hold a `.` (deck `hier_dotted_names`): `x` is not
// on the path `x.5.x1`.
TEST(LanguageValues, TheMultiplierOfAPathWithADottedName) {
    Opened deck(".subckt leaf a b\nr1 a b 1k\n.ends\n"
                ".subckt mid a b\nx1 a b leaf m=3\n.ends\n"
                "x.5 1 0 mid m=5\nx 1 0 leaf m=7\n");
    const string text = deck.hover(2, "r1");
    EXPECT_TRUE(contains(text, "`m` = 15 (x.5 m=5, x.5.x1 m=3)")) << text;
    EXPECT_TRUE(contains(text, "`m` = 7 (x m=7)")) << text;
}

// A subckt that no deck instantiates is evaluated as the top cell, with its
// defaults, once that session is computed.
TEST(LanguageHover, ASubcktWithNoInstanceIsTheTopCell) {
    Opened d(".subckt spare a b w=2\n"
             "r1 a b 'w*3'\n"
             ".ends\n");
    language::Hover waits = d.hover_at(2, "r1");
    ASSERT_TRUE(waits.waits.has_value());
    EXPECT_EQ(waits.waits->top, "spare");
    EXPECT_TRUE(contains(d.hover_at(2, "r1", false).text,
                         "_No values: the values are still being computed._"));
    d.deck->evaluate_as_top(waits.waits->top);
    string text = d.hover(2, "r1");
    EXPECT_TRUE(contains(text, "_No open deck instantiates `spare`: these are its values as the "
                               "top cell, with its defaults._\n\n**r1** \u2014 resistor\n"
                               "- `r` = 6 \u2014 `w*3` at deck.sp:3"))
        << text;
}

// The element of a parasitic line of an included DSPF has values, although
// the parser reads the file without the line.
TEST(LanguageHover, AParasiticLineGivesTheValuesOfItsElement) {
    Opened d(".include 'cell.dspf'\n"
             "xi in out vdd 0 inv\n",
             false);
    d.folder.write("cell.dspf", "*|DSPF 1.0\n"
                                "*|DIVIDER /\n"
                                "*|DELIMITER :\n"
                                ".SUBCKT inv A Y VDD VSS\n"
                                "*|NET A 1e-15\n"
                                "*|P (A I 0 0 0)\n"
                                "*|S (A:1 0 0)\n"
                                "R1 A A:1 10\n"
                                "C1 A:1 VSS 1e-16\n"
                                "R9 A:1 Y 1\n"
                                ".ENDS\n");
    d.deck = language::LanguageDeck::load({d.folder.file("deck.sp"), {}, nullptr});
    d.deck->evaluate();
    std::uint32_t dspf = 0;
    while (d.deck->document().files[dspf].path.find("cell.dspf") == string::npos) ++dspf;
    language::Place document{d.deck.get(), dspf, 0};
    d.deck->reader().begin_answer();
    language::Hover found = language::hover({document}, {7, 1}, true);
    EXPECT_EQ(found.text, "**R1** in `xi` \u2014 resistor\n- `r` = 10 \u2014 `10` at cell.dspf:8");
    // (not its other words)
    EXPECT_FALSE(language::hover({document}, {7, 4}, true).found);
}

// A value written as an expression shows what it evaluates to where it is one
// value; a node of an X line shows the port it connects, unless it has its
// name.
TEST(LanguageHints, AreTheValuesAndThePortNames) {
    Opened d(".param a='1+1'\n"
             ".subckt inv in out\n"
             "r1 in out 'a*2'\n"
             ".ends\n"
             ".subckt two in out\n"
             "r2 in out 'a*3'\n"
             ".ends\n"
             "x1 n1 out inv\n"
             "x2 n2 out two\n"
             "x3 n3 out two\n");
    EXPECT_EQ(d.value_hints(), (vector<string>{"1:14 = 2", "3:15 = 4"}));
    EXPECT_EQ(d.pin_hints(), (vector<string>{"8:3 in:", "9:3 in:", "10:3 in:"}));
}

// A section that several sections call is read once for each of them: its
// values and its port names are shown once.
TEST(LanguageHints, ASectionThatSeveralCallHasThemOnce) {
    Opened d(".lib 'deck.sp' tt\n"
             ".lib core\n"
             ".param x='1+1'\n"
             ".subckt inv a y\n"
             "r1 a y 'x*2'\n"
             ".ends\n"
             "x1 p q inv\n"
             ".endl\n"
             ".lib tt\n"
             ".lib 'deck.sp' core\n"
             ".endl\n"
             ".lib ff\n"
             ".lib 'deck.sp' core\n"
             ".endl\n");
    EXPECT_EQ(d.value_hints().size(), 2u);
    EXPECT_EQ(d.pin_hints().size(), 2u);
}

// A name can be written in more than one place, and one value counts: the last
// one, of the branch that is taken, in the first run. The other texts show
// nothing.
TEST(LanguageHints, AValueIsThatOfItsOwnText) {
    Opened twice(".param v='1+1' v='1+2'\n"
                 ".param v='1+3'\n"
                 "r1 1 0 r='v*2' r='v*3' tc1='v/8'\n");
    EXPECT_EQ(twice.value_hints(), (vector<string>{"2:14 = 4", "3:22 = 12", "3:32 = 500m"}));

    Opened branch(".param sel=0 a='1+1'\n"
                  ".if (sel==1)\n"
                  ".param a='2+3'\n"
                  "r1 1 0 'a*7'\n"
                  ".else\n"
                  "r1 1 0 'a*2'\n"
                  ".endif\n");
    EXPECT_EQ(branch.value_hints(), (vector<string>{"1:20 = 2", "6:12 = 4"}));

    Opened runs(".param a='1+1'\n"
                "r1 1 0 'a*2'\n"
                ".alter\n"
                ".param a='2+3' b='a+1'\n"
                "r1 1 0 'a*7'\n"
                "r2 1 0 'a*3'\n");
    EXPECT_EQ(runs.value_hints(), (vector<string>{"1:14 = 2", "2:12 = 4"}));
}
