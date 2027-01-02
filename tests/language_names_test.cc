// The answers of a language server about names (src/language/): the
// contexts a place is read in, where a name is defined, its uses, the calls
// between the cells, the nets through them, and the `.lib` sections that a
// file defines.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "deck/lib_file.h"
#include "language/calls.h"
#include "language/deck.h"
#include "language/definition.h"
#include "language/highlights.h"
#include "language/hints.h"
#include "language/nets.h"
#include "language/reader.h"
#include "language/references.h"
#include "language/values.h"
#include "temp_folder.h"
#include "text/decode.h"

using std::string;
using std::string_view;
using std::vector;

namespace language = spice::language;

namespace {

// The deck of a document written to a folder after a title line, with its
// facts computed unless `evaluated` is false. Its lines are counted from 1
// after the title.
struct Opened {
    TempFolder folder;
    std::unique_ptr<language::LanguageDeck> deck;

    explicit Opened(const string& text, bool evaluated = true) {
        language::DeckOptions options;
        options.path = folder.write("deck.sp", "* title\n" + text).string();
        deck = language::LanguageDeck::load(options);
        if (evaluated) deck->evaluate();
        deck->reader().begin_answer();
    }

    string_view text(std::uint32_t file = 0) const { return deck->document().files[file].text; }

    // The place of the word `word` on line `line` (from 1) of the document
    language::Place at(std::size_t line, string_view word) const {
        string_view all = text();
        std::size_t start = 0;
        for (std::size_t k = 0; k < line; ++k) start = all.find('\n', start) + 1;
        std::size_t end = all.find('\n', start);
        string_view on = all.substr(start, end - start);
        std::size_t found = 0;
        while (true) {
            found = on.find(word, found);
            bool before = found == 0 || !language::in_plain_name(on[found - 1]);
            std::size_t after = found + word.size();
            if (found == string_view::npos ||
                (before && (after == on.size() || !language::in_plain_name(on[after])))) {
                break;
            }
            ++found;
        }
        EXPECT_NE(found, string_view::npos) << word << " on line " << line;
        return language::Place{deck.get(), 0, start + found};
    }

    // `line:word` of a text of file `file`
    string where(std::uint32_t file, spice::Span span) const {
        string_view all = text(file);
        auto line = std::count(all.begin(), all.begin() + static_cast<long>(span.start), '\n');
        return std::to_string(line) + ":" + string(all.substr(span.start, span.len));
    }

    vector<string> definition(std::size_t line, string_view word) const {
        language::Definition found = language::definition({at(line, word)}, true);
        vector<string> places;
        for (const language::Target& target : found.found) {
            places.push_back(where(target.file, target.name));
        }
        return places;
    }

    vector<string> wheres(const vector<language::Found>& found) const {
        vector<string> places;
        for (const language::Found& text : found) places.push_back(where(text.file, text.span));
        return places;
    }
};

using Places = vector<string>;

TEST(LanguageSections, AreTheLibLinesOutsideASection) {
    spice::LibFile file(spice::decode_bytes(".lib tt\n"
                                            ".lib 'models.lib' ff\n"
                                            ".endl tt\n"
                                            ".LIB ss $ slow\n"
                                            ".endl\n"
                                            ".lib TT\n"
                                            ".endl\n"));
    EXPECT_EQ(file.defined_sections(), (vector<string>{"tt", "ss"}));
}

// A section is read with the document, for each spelling of `.lib` that the
// parser reads.
TEST(LanguageSections, AShortFormOfLibDefinesASection) {
    for (const char* command : {".lib", ".li"}) {
        Opened d(string(command) + " tt\n.param a=1\n.endl\n");
        EXPECT_EQ(d.deck->document().files.size(), 2u) << command;
    }
}

// A section that several sections call is read once for each of them. A place
// of it is given once.
TEST(LanguageSections, APlaceOfASectionThatSeveralCallIsGivenOnce) {
    Opened d(".lib core\n"
             ".subckt inv a y\n"
             "r1 a y 1\n"
             ".ends\n"
             "x1 p q inv\n"
             ".endl\n"
             ".lib tt\n"
             ".lib 'deck.sp' core\n"
             ".endl\n"
             ".lib ff\n"
             ".lib 'deck.sp' core\n"
             ".endl\n");
    const spice::editor::File& whole = d.deck->document().files[0];
    language::Place inv;
    ASSERT_TRUE(language::locate({d.deck.get(), 0, 0},
                                 spice::editor::place_of(whole, d.at(2, "inv").offset), inv));
    EXPECT_EQ(language::highlights(inv, true).marks.size(), 2u);
    EXPECT_EQ(language::pin_hints(inv, {0, 0}, {100, 0}, true).hints.size(), 2u);
    language::Calls top = language::calls({d.deck.get(), inv.file, 0}, language::Stands::TopLevel,
                                          true, language::Listing::ByLine, true);
    ASSERT_TRUE(top.known);
    EXPECT_EQ(top.calls.size(), 1u);
}

// A subckt is read in the instance paths that reach it: a name in its body
// is defined where each path finds it (parhier=local: the nearest scope).
TEST(LanguageContexts, ANameIsDefinedInEachInstancePath) {
    Opened d(".option parhier=local\n"
             ".param w=1\n"
             ".subckt cell a b\n"
             ".param inner='w*2'\n"
             "r1 a b inner\n"
             ".ends\n"
             ".subckt other a b w=2\n"
             "xo a b cell\n"
             ".ends\n"
             "x1 1 0 cell\n"
             "x2 1 0 other\n");
    Places found = d.definition(4, "w");
    std::sort(found.begin(), found.end());
    EXPECT_EQ(found, (Places{"2:w", "7:w"}));
    language::ScopeAnswer scope = language::scope_at({d.at(5, "r1")}, false, true);
    ASSERT_EQ(scope.result, language::ScopeAnswer::Result::Found);
    EXPECT_EQ(scope.scoped.how, language::How::Instances);
    Places paths = scope.scoped.paths;
    std::sort(paths.begin(), paths.end());
    EXPECT_EQ(paths, (Places{"x1", "x2.xo"}));
}

// Under the default parhier (global) the top level wins in every path
TEST(LanguageContexts, TheTopLevelWinsUnderParhierGlobal) {
    Opened d(".param w=1\n"
             ".subckt other a b w=2\n"
             "r1 a b w\n"
             ".ends\n"
             "x2 1 0 other\n");
    EXPECT_EQ(d.definition(3, "w"), (Places{"1:w"}));
}

TEST(LanguageContexts, AnUninstantiatedSubcktIsReadAsWritten) {
    Opened d(".param w=1\n"
             ".subckt spare a b\n"
             "r1 a b w\n"
             ".ends\n");
    // its values are those of a deck with it as the top cell, which is not there yet
    language::ScopeAnswer scope = language::scope_at({d.at(3, "r1")}, true, true);
    ASSERT_EQ(scope.result, language::ScopeAnswer::Result::Waits);
    EXPECT_EQ(scope.waits->top, "spare");
    EXPECT_EQ(d.definition(3, "w"), (Places{"1:w"}));
}

// A place in an `.if` branch that is not taken is read as if it were; a place
// after the block sees what the taken branch defines.
TEST(LanguageContexts, ABranchNotTakenIsReadAsTaken) {
    Opened d(".param sel=0\n"
             ".if (sel == 1)\n"
             ".param v=1\n"
             "r1 1 0 v\n"
             ".else\n"
             ".param v=2\n"
             "r2 1 0 v\n"
             ".endif\n"
             "r3 1 0 v\n");
    EXPECT_EQ(d.definition(4, "v"), (Places{"3:v"}));
    EXPECT_EQ(d.definition(7, "v"), (Places{"6:v"}));
    EXPECT_EQ(d.definition(9, "v"), (Places{"6:v"}));
}

// The facts of an answer are those that were there when it started.
TEST(LanguageContexts, AScopeWaitsForFactsThatArriveDuringTheAnswer) {
    Opened d(".subckt cell a b\n"
             "r1 a b 1\n"
             ".ends\n"
             "x1 1 0 cell\n",
             false);
    d.deck->evaluate();
    EXPECT_EQ(language::scope_at({d.at(2, "r1")}, false, true).result,
              language::ScopeAnswer::Result::Waits);
}

TEST(LanguageContexts, AnAnswerWaitsForTheFactsOfASubckt) {
    const char* text = ".param w=1\n"
                       ".subckt cell a b\n"
                       "r1 a b w\n"
                       ".ends\n"
                       "x1 1 0 cell\n";
    Opened d(text, false);
    EXPECT_TRUE(language::definition({d.at(3, "w")}, true).waits.has_value());
    // without waiting, it is read as written
    EXPECT_EQ(language::definition({d.at(3, "w")}, false).found.size(), 1u);
}

// (the facts of a deck with a million devices take seconds)
TEST(LanguageContexts, ANameThatIsTheSameInEveryInstanceWaitsForNothing) {
    Opened d(".subckt leaf a b\n"
             "r1 a b 1\n"
             ".ends\n"
             ".subckt cell a b\n"
             "x1 a b leaf\n"
             "x2 a b inner\n"
             ".subckt inner a b\n"
             "r1 a b 1\n"
             ".ends\n"
             "x3 a b nowhere\n"
             ".ends\n"
             "x1 1 0 cell\n",
             false);
    auto waits = [&](std::size_t line, string_view word) {
        return language::definition({d.at(line, word)}, true).waits.has_value();
    };
    EXPECT_FALSE(waits(5, "leaf"));
    EXPECT_EQ(d.definition(5, "leaf"), (Places{"1:leaf"}));
    EXPECT_FALSE(waits(2, "a"));
    EXPECT_EQ(d.definition(2, "a"), (Places{"1:a"}));
    EXPECT_FALSE(waits(10, "nowhere"));
    // the instances of a cell see what is defined inside it, and others do not
    EXPECT_TRUE(waits(6, "inner"));
    d.deck->evaluate();
    d.deck->reader().begin_answer();
    EXPECT_EQ(d.definition(5, "leaf"), (Places{"1:leaf"}));
    EXPECT_EQ(d.definition(6, "inner"), (Places{"7:inner"}));
}

// Another definition of the name can be the one that an instance sees
TEST(LanguageContexts, ANameWithSeveralDefinitionsWaitsForTheFacts) {
    Opened d(".subckt leaf a b\n"
             "r1 a b 1\n"
             ".ends\n"
             ".subckt cell a b\n"
             "x1 a b leaf\n"
             ".ends\n"
             ".subckt around a b\n"
             ".subckt LEAF a b\n"
             "r1 a b 2\n"
             ".ends\n"
             "x1 a b cell\n"
             ".ends\n"
             "x1 1 0 around\n",
             false);
    EXPECT_TRUE(language::definition({d.at(5, "leaf")}, true).waits.has_value());
}

// A MOSFET names the cards that the bin selection considers; another device
// names a card of its type; an R, C or L value names a card or a parameter.
TEST(LanguageDefinition, AModelWordNamesTheCardsOfItsDevice) {
    Opened d(".model nch.1 nmos level=54 lmin=0 lmax=1u\n"
             ".model nch.2 nmos level=54 lmin=1u lmax=2u\n"
             ".model dm d\n"
             ".model rm r\n"
             ".param rv=5\n"
             "m1 d g 0 0 nch l=0.5u w=1u\n"
             "d1 a 0 dm\n"
             "d2 a 0 rm\n"
             "r1 a 0 rm\n"
             "r2 a 0 rv\n");
    EXPECT_EQ(d.definition(6, "nch"), (Places{"1:nch.1", "2:nch.2"}));
    EXPECT_EQ(d.definition(7, "dm"), (Places{"3:dm"}));
    EXPECT_EQ(d.definition(8, "rm"), Places{});
    EXPECT_EQ(d.definition(9, "rm"), (Places{"4:rm"}));
    EXPECT_EQ(d.definition(10, "rv"), (Places{"5:rv"}));
}

// Where no bin of a level holds the device, HSPICE takes a card of a level above
TEST(LanguageDefinition, TheBinsOfALevelDoNotHideTheCardAboveThem) {
    Opened d(".model nch nmos level=1\n"
             ".subckt cell d\n"
             ".model nch.1 nmos level=1 lmin=1u lmax=2u wmin=1u wmax=2u\n"
             "m1 d d 0 0 nch w=5u l=5u\n"
             ".ends\n"
             "x1 a cell\n");
    EXPECT_EQ(d.definition(4, "nch"), (Places{"3:nch.1", "1:nch"}));
}

// The line of a word is the one of its level: a line of the top level after
// a subckt is not one of the body before it.
TEST(LanguageDefinition, ALineAfterASubcktIsOfItsOwnLevel) {
    Opened d(".model nch nmos level=54\n"
             ".subckt cell d g s\n"
             ".model nch nmos level=1\n"
             "m1 d g s s nch\n"
             ".ends\n"
             "m2 d g s s nch\n");
    EXPECT_EQ(d.definition(4, "nch"), (Places{"3:nch"}));
    EXPECT_EQ(d.definition(6, "nch"), (Places{"1:nch"}));
}

// A node of an X line names a port only when the line has as many nodes as
// the subckt has ports.
TEST(LanguageDefinition, APinNamesAPortWhenTheNodesMatch) {
    Opened d(".subckt inv a y\n"
             "r1 a y 1\n"
             ".ends\n"
             "x1 n1 n2 inv\n"
             "x2 n1 n2 n3 inv\n");
    EXPECT_EQ(d.definition(4, "n2"), (Places{"1:y"}));
    EXPECT_EQ(d.definition(5, "n2"), Places{});
    EXPECT_EQ(d.definition(5, "inv"), (Places{"1:inv"}));
    language::Hints names = language::pin_hints(d.at(1, "inv"), {0, 0}, {9, 0}, true);
    ASSERT_EQ(names.hints.size(), 2u);
    EXPECT_EQ(names.hints[0].label, "a:");
    EXPECT_EQ(names.hints[1].label, "y:");
}

// A node is on the port of its net name: a `\` that HSPICE takes out of a name (deck
// `name_backslash`) and the other names of ground (deck `nr_port_gnd`) make no other name.
TEST(LanguageDefinition, ANodeFindsItsPortInEverySpelling) {
    Opened d(".subckt inv a\\[0\\] GND\n"
             "r1 A[0] 0 1k\n"
             ".ends\n"
             ".subckt top a[0] y\n"
             "x1 a[0] y inv\n"
             ".ends\n");
    EXPECT_EQ(d.definition(2, "A"), (Places{"1:a\\[0\\]"}));
    EXPECT_EQ(d.definition(2, "0 1k"), (Places{"1:GND"}));
    EXPECT_EQ(language::references({d.at(2, "A")}, true).declarations.size(), 1u);
    // the first node of the X line has the name of its port: no hint
    language::Hints names = language::pin_hints(d.at(1, "inv"), {0, 0}, {9, 0}, true);
    ASSERT_EQ(names.hints.size(), 1u);
    EXPECT_EQ(names.hints[0].label, "GND:");
}

// The suffix of a bin is any text (`bin_base` in models/bin_rules.h).
TEST(LanguageReferences, OfABinAreTheLinesOfItsBaseName) {
    Opened d(".model nch.a nmos level=54 lmin=0 lmax=1u\n"
             "m1 d g 0 0 nch l=0.5u w=1u\n");
    EXPECT_EQ(d.wheres(language::references({d.at(1, "nch.a")}, true).uses), (Places{"2:nch"}));
}

// The callee of an X line is the subckt that the engine finds from its level:
// a nested definition first.
TEST(LanguageDefinition, ACalleeIsTheSubcktTheEngineFinds) {
    Opened d(".subckt cell a b\n"
             "r1 a b 1\n"
             ".ends\n"
             ".subckt outer a b\n"
             ".subckt cell a b\n"
             "r2 a b 2\n"
             ".ends\n"
             "xi a b cell\n"
             ".ends\n"
             "x1 1 0 outer\n"
             "x2 1 0 cell\n");
    EXPECT_EQ(d.definition(8, "cell"), (Places{"5:cell"}));
    EXPECT_EQ(d.definition(11, "cell"), (Places{"1:cell"}));
}

// The text of a subckt that a later one of its name replaces names nothing.
TEST(LanguageDefinition, AReplacedSubcktNamesNothing) {
    Opened d(".subckt outer a b\n"
             ".subckt cell a b\n"
             "rc a b 2\n"
             ".ends\n"
             ".subckt cell a b\n"
             "rc a b 3\n"
             ".ends\n"
             "xc a b cell\n"
             ".ends\n"
             "x1 1 0 outer\n");
    EXPECT_EQ(d.definition(3, "a"), Places{});
    EXPECT_EQ(d.definition(6, "a"), (Places{"5:a"}));
    EXPECT_EQ(d.definition(8, "cell"), (Places{"5:cell"}));
}

// The name of a parameter can hold a `.` or a `$`: `a.b` is one name, no use of
// `a`.
TEST(LanguageDefinition, ANameWithADotOrADollarIsOneName) {
    Opened d(".param a=7 b=5 a$b=3 a.b=11\n"
             "r1 1 0 'a$b*2'\n"
             "r2 1 0 'a.b*2'\n"
             "r3 1 0 'a*2+b'\n");
    EXPECT_EQ(d.definition(2, "a$b"), (Places{"1:a$b"}));
    EXPECT_EQ(d.definition(3, "a.b"), (Places{"1:a.b"}));
    EXPECT_EQ(d.wheres(language::references({d.at(1, "a")}, true).uses), (Places{"4:a"}));
}

// A parameter that no `.param` defines is defined where a sweep names it (deck
// `point_first_dc`); a `.param` after the sweep defines it (`point_first_before`).
TEST(LanguageDefinition, ANameOfASweepAloneIsDefinedThere) {
    const string lines = "r1 a 0 'k*1k'\nr2 a 0 'q*1k'\nv1 a 0 1\n.dc k 3 5 1 sweep data=d1\n"
                         ".data d1 q\n4\n.enddata\n";
    Opened alone(lines);
    EXPECT_EQ(alone.definition(1, "k"), (Places{"4:k"}));
    EXPECT_EQ(alone.definition(2, "q"), (Places{"5:q"}));
    Opened defined(lines + ".param k=9\n");
    EXPECT_EQ(defined.definition(1, "k"), (Places{"8:k"}));
}

// The uses of a name are the words whose definition is it.
TEST(LanguageReferences, AreTheInverseOfTheDefinition) {
    Opened d(".option parhier=local\n"
             ".param w=1\n"
             ".subckt cell a b w=2\n"
             "r1 a b w\n"
             ".ends\n"
             "x1 1 0 cell\n"
             "r2 1 0 w\n");
    language::References found = language::references({d.at(2, "w")}, true);
    EXPECT_EQ(d.wheres(found.declarations), (Places{"2:w"}));
    EXPECT_EQ(d.wheres(found.uses), (Places{"7:w"}));
    found = language::references({d.at(3, "cell")}, true);
    EXPECT_EQ(d.wheres(found.uses), (Places{"6:cell"}));
}

TEST(LanguageHighlights, MarkTheDefinitionAndTheUses) {
    Opened d(".param p=1\n"
             "r1 1 0 p\n"
             ".param f(x)='x*p'\n");
    language::Highlights marks = language::highlights(d.at(2, "p"), true);
    ASSERT_EQ(marks.marks.size(), 3u);
    EXPECT_TRUE(marks.marks[0].defined);
    EXPECT_EQ(d.where(0, marks.marks[0].span), "1:p");
    // an argument of a function: its uses in the body
    marks = language::highlights(d.at(3, "x"), true);
    ASSERT_EQ(marks.marks.size(), 2u);
    EXPECT_EQ(d.where(0, marks.marks[1].span), "3:x");
}

TEST(LanguageCalls, ACellCallsTheSubcktsOfItsXLines) {
    Opened d(".subckt inv a y\n"
             "r1 a y 1\n"
             ".ends\n"
             ".subckt buf a y\n"
             "x1 a m inv\n"
             "x2 m y inv\n"
             ".ends\n"
             "xb 1 2 buf\n");
    language::Calls out = language::calls(d.at(4, "buf"), language::Stands::Subckt, true,
                                          language::Listing::ByCell, true);
    ASSERT_TRUE(out.known);
    ASSERT_EQ(out.calls.size(), 1u);
    EXPECT_EQ(out.calls[0].item.name, "inv");
    EXPECT_EQ(out.calls[0].lines.size(), 2u);
    language::Calls in = language::calls(d.at(1, "inv"), language::Stands::Subckt, false,
                                         language::Listing::ByLine, true);
    ASSERT_EQ(in.calls.size(), 2u);
    EXPECT_EQ(in.calls[0].item.stands, language::Stands::Line);
}

// Every ground name is one net, a `.global` name is one net in every cell,
// and a net goes down through the pins of an X line and up from a port.
TEST(LanguageNets, FollowTheEngineKeys) {
    Opened d(".global vdd\n"
             ".subckt buf in out\n"
             "r1 in mid 1\n"
             "r2 mid out 1\n"
             "r3 vdd 0 1\n"
             ".ends\n"
             "x1 a b buf\n"
             "r9 b gnd 1\n"
             "r8 vdd 0 1\n");
    language::Reader& reader = d.deck->reader();
    auto net = [&](std::size_t line, string_view word) {
        language::NetAt found;
        language::Place place = d.at(line, word);
        EXPECT_TRUE(language::net_named(reader, place.file, place.offset, found));
        return found;
    };
    EXPECT_EQ(net(8, "gnd").net, net(9, "0").net);
    EXPECT_EQ(net(5, "vdd").net, net(9, "vdd").net);
    EXPECT_EQ(language::net_places(reader, net(3, "mid").net).size(), 2u);
    std::size_t more = 0;
    vector<language::Hop> down = language::down(reader, net(7, "a").net, more);
    ASSERT_EQ(down.size(), 1u);
    EXPECT_EQ(down[0].name, "in");
    language::NetAt port = net(2, "in");
    EXPECT_TRUE(port.is_port);
    vector<language::Hop> up = language::up(reader, port.net, more);
    ASSERT_EQ(up.size(), 1u);
    EXPECT_EQ(up[0].name, "a");
}

} // namespace
