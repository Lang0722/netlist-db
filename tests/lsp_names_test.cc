// Sessions of the language server: what a word of a deck names, by its place
// on its line, asked at the marked places of small decks.
#include <gtest/gtest.h>

#include <charconv>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "lsp_harness.h"

using namespace lsp_test;

namespace {

// A deck with the forms of a real one: a library with bins, a file of cells,
// nodes and keys that have the names of parameters. A `<n>` marks a place
// that the tests ask about.
const char* const kRealTop = "* real deck\n"
                             ".option post\n"
                             ".param vdd=1.8 w=5u\n"
                             ".include 'cells.inc'\n"
                             ".lib 'pdk.lib' tt\n"
                             ".global vdd! gnd!\n"
                             "vsup <1>vdd 0 <2>vdd\n"
                             "x1 in mid vdd 0 inv <3>wn=2u\n"
                             "x2 <4>mid out vdd 0 inv\n"
                             "+ <5>wn='<6>w*2'\n"
                             "xb out tie buf2\n"
                             "m9 out in 0 0 <7>nch <8>w=<9>w l=0.1u\n"
                             "r1 <10>out 0 'vdd*1k'\n"
                             "c1 out 0 1p\n"
                             ".subckt buf2 a y\n"
                             "xa a m <11>vdd 0 inv\n"
                             "xb m y vdd 0 inv wn=3u\n"
                             ".ends <12>buf2\n"
                             "<13>x9 in out nosuch\n"
                             ".end\n";
const char* const kRealCells = ".subckt inv a y vdd vss wn=1u lp=0.1u\n"
                               "mp y a vdd vdd pch <20>w='wn*2' l=<21>lp\n"
                               "mn y <22>a vss vss nch w=wn l=lp\n"
                               ".ends <23>inv\n";
const char* const kRealPdk = ".lib tt\n"
                             ".param tox=2n\n"
                             ".model nch.1 nmos level=54 lmin=0 lmax=1u <30>tox=<31>tox\n"
                             ".model nch.2 nmos level=54 lmin=1u lmax=10u tox=tox\n"
                             ".model pch pmos level=54\n"
                             ".endl tt\n";

// The place of a mark: its number, its line and its column
struct Mark {
    std::uint32_t number = 0;
    std::uint32_t line = 0;
    std::uint32_t column = 0;
};

// The text without its `<n>` marks, and the place of each
std::pair<std::string, std::vector<Mark>> marks(const std::string& text) {
    std::string out;
    std::vector<Mark> found;
    std::uint32_t line_no = 0;
    for (std::size_t start = 0; start < text.size(); ++line_no) {
        std::size_t end = text.find('\n', start);
        end = end == std::string::npos ? text.size() : end + 1;
        std::string rest = text.substr(start, end - start);
        start = end;
        std::uint32_t column = 0;
        for (std::size_t at = rest.find('<'); at != std::string::npos; at = rest.find('<')) {
            std::size_t close = rest.find('>', at);
            std::uint32_t number = 0;
            const char* first = rest.data() + at + 1;
            const char* last = rest.data() + (close == std::string::npos ? at + 1 : close);
            std::from_chars_result read = std::from_chars(first, last, number);
            if (close != std::string::npos && first != last && read.ec == std::errc() &&
                read.ptr == last) {
                out += rest.substr(0, at);
                column += static_cast<std::uint32_t>(at);
                found.push_back({number, line_no, column});
                rest = rest.substr(close + 1);
            } else {
                out += rest.substr(0, at + 1);
                column += static_cast<std::uint32_t>(at + 1);
                rest = rest.substr(at + 1);
            }
        }
        out += rest;
    }
    return {out, found};
}

// What the server answers at a mark: the places of the definition and of the
// references, as `file:line:column` (line from 1), and the hover
struct Answered {
    std::string definition;
    std::string references;
    std::string hover;
};

std::string places_text(const Value& result) {
    auto one = [](const Value& location) {
        Place found = place(location);
        return std::get<0>(found) + ":" + std::to_string(std::get<1>(found) + 1) + ":" +
               std::to_string(std::get<2>(found));
    };
    if (result.is_null()) return "";
    if (result.kind() != Value::Kind::Array) return one(result);
    std::string all;
    for (const Value& location : result.elements()) {
        all += (all.empty() ? "" : " ") + one(location);
    }
    return all;
}

// What the server answers at each mark of the files `files` (name and text
// with marks), written to a new folder and all opened
std::map<std::uint32_t, Answered> answers_at_marks(
    const std::vector<std::pair<std::string, std::string>>& files) {
    Folder folder;
    std::vector<std::pair<std::string, std::vector<Mark>>> texts;
    for (const auto& file : files) {
        texts.push_back(marks(file.second));
        folder.write(file.first, texts.back().first);
    }
    Batch s;
    std::vector<std::pair<std::uint32_t, std::vector<std::uint64_t>>> asked;
    for (std::size_t f = 0; f < files.size(); ++f) {
        std::string uri = folder.uri(files[f].first);
        s.open(uri, texts[f].first);
        for (const Mark& mark : texts[f].second) {
            std::vector<std::uint64_t> ids;
            for (const char* method : {"definition", "references", "hover"}) {
                ids.push_back(s.request(std::string("textDocument/") + method,
                                        position_params(uri, mark.line, mark.column, false)));
            }
            asked.emplace_back(mark.number, ids);
        }
    }
    Answers a = s.run();
    std::map<std::uint32_t, Answered> answers;
    for (const auto& mark : asked) {
        answers[mark.first] = {places_text(a.result(mark.second[0])),
                               places_text(a.result(mark.second[1])),
                               string_of(a.result(mark.second[2])["contents"]["value"])};
    }
    return answers;
}

} // namespace

// A word of an element is read by its place on the line, not by its name: a
// node is a net also when a parameter has its name, the key of a device
// parameter is not a `.param`, the key of an X line is a parameter of the
// subckt, and a model name finds the cards of its bins.
TEST(LspNames, AWordIsReadByItsPlaceOnTheLine) {
    std::map<std::uint32_t, Answered> answers =
        answers_at_marks({{"top.sp", kRealTop}, {"cells.inc", kRealCells}, {"pdk.lib", kRealPdk}});
    auto definition = [&](std::uint32_t mark) { return answers[mark].definition; };
    auto references = [&](std::uint32_t mark) { return answers[mark].references; };
    auto hover = [&](std::uint32_t mark) { return answers[mark].hover; };
    // `vsup vdd 0 vdd`: the first `vdd` is a net, the last one the parameter
    EXPECT_EQ(definition(1), "");
    EXPECT_EQ(hover(1), "");
    // (its uses go on in the subckt that an X line gives it to)
    EXPECT_EQ(references(1), "top.sp:7:5 top.sp:8:10 top.sp:9:11 cells.inc:2:7 cells.inc:2:11");
    EXPECT_EQ(definition(2), "top.sp:3:7");
    EXPECT_EQ(references(2), "top.sp:7:11 top.sp:13:10");
    // `wn=` of an X line, also on its `+` line: the parameter of `inv`, and
    // the hover gives what the line passes
    EXPECT_EQ(definition(3), "cells.inc:1:24");
    EXPECT_EQ(definition(5), "cells.inc:1:24");
    EXPECT_TRUE(ends_with(hover(3), "**x1** — instance\n- `wn` = 2u (2e-6) — `2u` at top.sp:8"))
        << hover(3);
    EXPECT_TRUE(ends_with(hover(5), "**x2** — instance\n- `wn` = 10u (1e-5) — `w*2` at top.sp:10"))
        << hover(5);
    EXPECT_EQ(references(3), "top.sp:8:20 top.sp:10:2 top.sp:17:17 cells.inc:2:22 cells.inc:3:21");
    // `m9 ... nch w=w`: the model with bins, the key of the device, and the
    // parameter in the value
    EXPECT_EQ(definition(7), "pdk.lib:3:7 pdk.lib:4:7");
    EXPECT_TRUE(contains(hover(7), "The first of 2 cards")) << hover(7);
    EXPECT_EQ(references(7), "top.sp:12:14 cells.inc:3:15");
    EXPECT_EQ(definition(8), "");
    EXPECT_TRUE(starts_with(hover(8), "**m9** — mosfet, model `nch`\n- `w` = 5u")) << hover(8);
    EXPECT_EQ(definition(9), "top.sp:3:15");
    // the uses of `.param w` are the values that read it, not the `w=` keys
    // of the devices
    EXPECT_EQ(references(9), "top.sp:10:6 top.sp:12:20");
    EXPECT_EQ(references(6), "top.sp:10:6 top.sp:12:20");
    // a net of the top level: no definition, and every place that connects
    // it; then where it goes on below: `a` of `buf2` (by `xb`) and from there
    // `a` of `inv`, and `y` of `inv` (by `x2`)
    EXPECT_EQ(definition(10), "");
    EXPECT_EQ(references(10),
              "top.sp:9:7 top.sp:11:3 top.sp:12:3 top.sp:13:3 top.sp:14:3 top.sp:19:6 "
              "top.sp:16:3 cells.inc:2:5 cells.inc:3:5 cells.inc:2:3 cells.inc:3:3");
    // a pin of an X line: the definition is the port of the subckt, the
    // references are the net where the line is, and below it
    EXPECT_EQ(definition(4), "cells.inc:1:12");
    EXPECT_EQ(references(4),
              "top.sp:8:6 top.sp:9:3 cells.inc:2:5 cells.inc:3:5 cells.inc:2:3 cells.inc:3:3");
    EXPECT_EQ(references(11), "top.sp:16:7 top.sp:17:7 cells.inc:2:7 cells.inc:2:11");
    // a port: its net in the body, and the pins that connect it
    EXPECT_EQ(definition(22), "cells.inc:1:12");
    EXPECT_EQ(references(22),
              "cells.inc:2:5 cells.inc:3:5 top.sp:8:3 top.sp:9:3 top.sp:16:3 top.sp:17:3");
    // the keys of a device and of a `.model` card are no parameters
    EXPECT_EQ(definition(20), "");
    EXPECT_TRUE(contains(hover(20), "**mp** in `x1` — mosfet, model `pch`")) << hover(20);
    EXPECT_EQ(definition(30), "");
    EXPECT_EQ(hover(30), "");
    EXPECT_EQ(definition(31), "pdk.lib:2:7");
    EXPECT_EQ(references(31), "pdk.lib:3:46 pdk.lib:4:48");
    // names after `.ends`, and a subckt default read in the body
    EXPECT_EQ(definition(12), "top.sp:15:8");
    EXPECT_EQ(definition(23), "cells.inc:1:8");
    EXPECT_EQ(definition(21), "cells.inc:1:30");
}

namespace {

// A deck with a `.param` function, nested and repeated definitions, an `.if`
// block, a nested `.lib` section, output variables and an `.alter` block.
const char* const kFormsTop = "* forms\n"
                              ".param x=5 a=1 b=2\n"
                              ".param f(x,y)='<1>x*<2>y+<3>a'\n"
                              ".param g='<4>f(a,<5>b)'\n"
                              ".subckt outer p q k=1\n"
                              ".param loc='<6>k*2'\n"
                              ".subckt inner p q\n"
                              "r1 <7>p q '<8>loc*<9>k'\n"
                              ".ends inner\n"
                              "xi p q <10>inner\n"
                              "r2 p q 1\n"
                              ".ends outer\n"
                              ".subckt dup a b\n"
                              "r1 a b 1\n"
                              ".ends\n"
                              ".subckt dup a b\n"
                              "r1 a b 2\n"
                              ".ends\n"
                              "xd 1 0 <11>dup\n"
                              "xo 1 0 outer\n"
                              ".if (<12>a > <13>b)\n"
                              "r3 1 0 '<14>g'\n"
                              ".param cond=1\n"
                              ".elseif (a == 1)\n"
                              "r3 1 0 2\n"
                              ".endif\n"
                              "r4 1 0 '<15>cond'\n"
                              ".lib 'forms.lib' top\n"
                              "r5 1 0 '<16>deep'\n"
                              ".model <17>rm r\n"
                              "r6 1 0 <18>rm 1k\n"
                              ".ic v(<19>out)=1\n"
                              ".print v(<20>a)\n"
                              "e1 out 0 vol='v(<21>a)*<22>b'\n"
                              ".alter\n"
                              ".param a=3\n"
                              "r7 1 0 '<23>a'\n"
                              ".end\n";
const char* const kFormsLib = ".lib top\n"
                              ".lib 'forms.lib' sub\n"
                              ".param t='<30>deep*2'\n"
                              ".endl top\n"
                              ".lib sub\n"
                              ".param deep=7\n"
                              ".endl sub\n";

} // namespace

// A name is read where it stands: an argument of a function in its body, a
// node in an output variable, a definition of an `.alter` block only inside
// that block.
TEST(LspNames, ANameIsReadWhereItStands) {
    std::map<std::uint32_t, Answered> answers =
        answers_at_marks({{"forms.sp", kFormsTop}, {"forms.lib", kFormsLib}});
    auto definition = [&](std::uint32_t mark) { return answers[mark].definition; };
    auto hover = [&](std::uint32_t mark) { return answers[mark].hover; };
    // `.param f(x,y)='x*y+a'`: `x` and `y` are the arguments, not the `.param
    // x` of the deck; `a` is the parameter
    EXPECT_EQ(definition(1), "forms.sp:3:9");
    EXPECT_EQ(definition(2), "forms.sp:3:11");
    EXPECT_TRUE(starts_with(hover(1), "argument of the function")) << hover(1);
    EXPECT_EQ(definition(4), "forms.sp:3:7");
    EXPECT_EQ(definition(5), "forms.sp:2:15");
    // `.alter` defines `a` again on line 36: the first run finds its own
    // definition, the block finds the new one; the value is that of the first
    // run, with the caveat
    for (std::uint32_t first_run : {3u, 12u}) {
        EXPECT_EQ(definition(first_run), "forms.sp:2:11") << "mark " << first_run;
    }
    EXPECT_EQ(definition(23), "forms.sp:36:7");
    EXPECT_TRUE(contains(hover(23), "**a** = 1") && contains(hover(23), "changed by .alter #1"))
        << hover(23);
    // `a` of `v(a)` is a node, in a command and in an expression
    for (std::uint32_t node : {19u, 20u, 21u}) {
        EXPECT_EQ(definition(node), "") << "mark " << node;
        EXPECT_EQ(hover(node), "") << "mark " << node;
    }
    EXPECT_EQ(definition(22), "forms.sp:2:15");
    // nested definitions: the body of `inner` reads the parameters of
    // `outer`, and its own ports
    EXPECT_EQ(definition(7), "forms.sp:7:14");
    EXPECT_EQ(definition(8), "forms.sp:6:7");
    EXPECT_EQ(definition(9), "forms.sp:5:18");
    EXPECT_TRUE(ends_with(hover(8), "**loc**\n- in `xo.xi`: 2 — `k*2` at forms.sp:6")) << hover(8);
    EXPECT_EQ(definition(10), "forms.sp:7:8");
    // a name defined twice: the last definition
    EXPECT_EQ(definition(11), "forms.sp:16:8");
    // an `.if` block: its conditions, and what a branch defines
    EXPECT_EQ(definition(13), "forms.sp:2:15");
    // `cond` is defined in the branch that is not taken (`a > b` is false):
    // the top level reads no `cond`
    EXPECT_EQ(definition(15), "");
    EXPECT_TRUE(contains(hover(14), "**g** = 3")) << hover(14);
    // a section that a section loads
    EXPECT_EQ(definition(16), "forms.lib:6:7");
    EXPECT_EQ(definition(30), "forms.lib:6:7");
    EXPECT_TRUE(ends_with(hover(30), "**deep** = 7 — `7` at forms.lib:6")) << hover(30);
    EXPECT_EQ(definition(18), "forms.sp:30:7");
}

// A word after the nodes of an R, C or L line is a model when a `.model` card
// of that name is visible, else a value (the query engine reads the line so:
// deck `res_model`).
TEST(LspNames, AWordAfterTheNodesOfAResistorIsAModelOrAValue) {
    const char* rcl = "* the word after the nodes of an R, C or L line\n"
                      ".param rval=1k\n"
                      ".model <1>rmod r rsh=100\n"
                      ".model cmod c cj=1m\n"
                      "r1 a b <2>rmod l=1u w=1u\n"
                      "c1 a 0 <3>cmod l=1u w=1u\n"
                      "r2 a b <4>rval\n"
                      "r3 a b 'rval*2'\n"
                      ".end\n";
    std::map<std::uint32_t, Answered> answers = answers_at_marks({{"rcl.sp", rcl}});
    EXPECT_EQ(answers[2].definition, "rcl.sp:3:7");
    EXPECT_TRUE(starts_with(answers[2].hover, "model")) << answers[2].hover;
    EXPECT_EQ(answers[3].definition, "rcl.sp:4:7");
    EXPECT_EQ(answers[4].definition, "rcl.sp:2:7");
    // the line is a use of the model
    EXPECT_EQ(answers[1].references, "rcl.sp:5:7");
}

// A word that is not a name of the deck leads nowhere: the text of the title
// line and of a comment, a node of `.global`, `.ic`, `.nodeset` and
// `.connect` that has the name of a parameter, a word of an output command
// that is not in an expression.
TEST(LspNames, AWordThatIsNoNameHasNoDefinition) {
    const char* words = "test of <1>inv and <2>vdd in the title\n"
                        ".param vdd=1.8 half='vdd/2' $ uses <3>half of <4>vdd\n"
                        ".global <5>vdd gnd\n"
                        ".subckt inv a y vdd\n"
                        "r1 a y 'half*1k' $ <6>vdd is a port here\n"
                        ".ic <7>y=0.9\n"
                        ".ends <8>inv\n"
                        "x1 in out vdd inv\n"
                        ".ic <9>vdd=1.8 out='<10>half'\n"
                        ".nodeset v(<11>vdd)=1\n"
                        ".connect out <12>vdd\n"
                        ".print tran <13>half par('<14>half*2')\n"
                        "+ <17>half\n"
                        ".dc <15>half 0 1 0.1\n"
                        "* <16>half in a comment line\n"
                        ".end\n";
    std::map<std::uint32_t, Answered> answers = answers_at_marks({{"words.sp", words}});
    auto definition = [&](std::uint32_t mark) { return answers[mark].definition; };
    for (std::uint32_t no_name : {1u, 2u, 3u, 4u, 6u, 16u}) {
        EXPECT_EQ(definition(no_name), "") << "mark " << no_name << ": a title or a comment";
    }
    for (std::uint32_t node : {5u, 9u, 11u, 12u}) {
        EXPECT_EQ(definition(node), "") << "mark " << node << ": a node of the top level";
    }
    // a node of `.ic` in a subckt is its port
    EXPECT_EQ(definition(7), "words.sp:4:14");
    EXPECT_EQ(definition(8), "words.sp:4:8");
    // an expression names the parameter, and so does the variable of `.dc`
    for (std::uint32_t parameter : {10u, 14u, 15u}) {
        EXPECT_EQ(definition(parameter), "words.sp:2:15") << "mark " << parameter;
    }
    for (std::uint32_t output : {13u, 17u}) {
        EXPECT_EQ(definition(output), "") << "mark " << output << ": a word of `.print`";
    }
}
