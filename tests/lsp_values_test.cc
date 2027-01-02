// Sessions of the language server: the values of a deck in its hovers and
// between the words of its lines.
#include <gtest/gtest.h>

#include <chrono>
#include <string>
#include <vector>

#include "lsp_harness.h"
#include "time_limit.h"

using namespace lsp_test;

namespace {

const char* const kValues = "* values\n"
                            ".param vdd_v=1.8 half='vdd_v/2'\n"
                            ".subckt inv a y wn=1u\n"
                            "mn y a 0 0 nch w='wn*2' l=0.1u\n"
                            "r1 a y 'wn*1e9'\n"
                            ".ends\n"
                            "x1 in out inv wn=2u\n"
                            "x2 in out inv\n"
                            "r1 out 0 'half*1k'\n"
                            ".subckt lone a b k=3\n"
                            "r1 a b 'k*1k'\n"
                            ".ends\n"
                            ".subckt once a b g=2\n"
                            "r1 a b 'g*10'\n"
                            ".ends\n"
                            "x3 in out once\n"
                            ".model nch nmos level=1\n"
                            ".end\n";

// `kValues` as `values.sp` in a new folder, open in `s`; its URI
std::string open_values(const Folder& folder, Batch& s) {
    folder.write("values.sp", kValues);
    std::string uri = folder.uri("values.sp");
    s.open(uri, kValues);
    return uri;
}

} // namespace

TEST(LspValues, AHoverGivesTheValuesOfAParameter) {
    Folder folder;
    Batch s;
    std::string uri = open_values(folder, s);
    auto top = s.at("textDocument/hover", uri, 1, 18);
    auto in_subckt = s.at("textDocument/hover", uri, 3, 20);
    auto one_instance = s.at("textDocument/hover", uri, 13, 8);
    auto no_instance = s.at("textDocument/hover", uri, 10, 8);
    Answers a = s.run();
    EXPECT_EQ(values_of(a, top), "**half** = 900m (0.9) — `vdd_v/2` at values.sp:2");
    // one value for each instance, with the definition that gave it: the X
    // line of `x1`, the default of the subckt for `x2`
    EXPECT_EQ(values_of(a, in_subckt), "**wn**\n- in `x1`: 2u (2e-6) — `2u` at values.sp:7\n"
                                       "- in `x2`: 1u (1e-6) — `1u` at values.sp:3");
    EXPECT_EQ(values_of(a, one_instance), "**g**\n- in `x3`: 2 — `2` at values.sp:13");
    EXPECT_EQ(values_of(a, no_instance),
              "_No open deck instantiates `lone`: these are its values as the top cell, with "
              "its defaults._\n\n**k** = 3 — `3` at values.sp:10");
    // the statement that defines the name comes first, as before
    std::string whole = string_of(a.result(in_subckt)["contents"]["value"]);
    EXPECT_TRUE(
        starts_with(whole, "parameter (values.sp:3)\n\n```spice\n.subckt inv a y wn=1u\n```"))
        << whole;
}

TEST(LspValues, AHoverGivesTheValuesOfAnElement) {
    Folder folder;
    Batch s;
    std::string uri = open_values(folder, s);
    auto top = s.at("textDocument/hover", uri, 8, 0);
    auto in_subckt = s.at("textDocument/hover", uri, 3, 0);
    Answers a = s.run();
    EXPECT_EQ(values_of(a, top), "**r1** — resistor\n- `r` = 900 — `half*1k` at values.sp:9");
    EXPECT_EQ(values_of(a, in_subckt), "**mn** in `x1` — mosfet, model `nch`\n"
                                       "- `w` = 4u (4e-6) — `wn*2` at values.sp:4\n"
                                       "- `l` = 100n (1e-7) — `0.1u` at values.sp:4\n\n"
                                       "**mn** in `x2` — mosfet, model `nch`\n"
                                       "- `w` = 2u (2e-6) — `wn*2` at values.sp:4\n"
                                       "- `l` = 100n (1e-7) — `0.1u` at values.sp:4");
}

// A value is shown in the text where it is one value: at the top level and in
// a subckt with one instance; not in `inv` (two instances with two values)
// and not in `lone` (no instance).
TEST(LspValues, ValuesAreShownInTheTextWhereTheyAreOneValue) {
    Folder folder;
    Batch s;
    std::string uri = open_values(folder, s);
    auto hints = s.request("textDocument/inlayHint", all_lines(uri));
    Answers a = s.run();
    EXPECT_EQ(hints_of(a.result(hints)),
              (Hints{{1, 31, "= 900m"}, {8, 18, "= 900"}, {13, 13, "= 20"}}));
}

// The values are those of the text in the editor: a change that is not saved
// is evaluated, and a value computed before the change is not given again.
TEST(LspValues, TheValuesFollowTheTextInTheEditor) {
    {
        Folder folder;
        Batch s;
        std::string uri = open_values(folder, s);
        auto before = s.at("textDocument/hover", uri, 1, 18);
        Answers a = s.run();
        EXPECT_TRUE(starts_with(values_of(a, before), "**half** = 900m"));
    }
    Folder folder;
    Batch s;
    std::string uri = open_values(folder, s);
    s.at("textDocument/hover", uri, 1, 18);
    s.change(uri, replaced(kValues, "vdd_v=1.8", "vdd_v=3.3"));
    auto after = s.at("textDocument/hover", uri, 1, 18);
    auto hints = s.request("textDocument/inlayHint", all_lines(uri));
    Answers a = s.run();
    EXPECT_EQ(values_of(a, after), "**half** = 1.65 — `vdd_v/2` at values.sp:2");
    Hints values = hints_of(a.result(hints));
    ASSERT_GE(values.size(), 2u);
    EXPECT_EQ(values[1], (Hint{8, 18, "= 1.65k"}));
}

// A file opened for itself is evaluated in the deck that reads it: the
// instances of its subckt, and the parameters of that deck.
TEST(LspValues, AFileIsEvaluatedInTheDeckThatReadsIt) {
    Folder folder;
    std::string top = folder.uri("top.sp");
    std::string cells = folder.uri("cells.inc");
    Batch s;
    s.open(top, kTop);
    s.open(cells, kCells);
    // `wn` of `mn y a vss vss nch w=wn`
    auto wn = s.at("textDocument/hover", cells, 1, 22);
    Answers a = s.run();
    EXPECT_EQ(values_of(a, wn),
              "_Evaluated in the deck `top.sp`._\n\n**wn**\n- in `x1`: 2u (2e-6) — `2u` at "
              "top.sp:5");
}

// The editor can ask for no values in the text, and a request that waits can
// be cancelled.
// A deck keeps the values of a few subckts that nothing instantiates. Those
// that it dropped are computed again.
TEST(LspValues, ASubcktWhoseValuesWereDropped) {
    std::string text = "* cells\n";
    const std::size_t cells = spice::language::kMaxTopCells + 1;
    for (std::size_t k = 0; k < cells; ++k) {
        text += ".subckt c" + std::to_string(k) + " a b\nr1 a b 1k\n.ends\n";
    }
    Folder folder;
    folder.write("cells.sp", text);
    const std::string uri = folder.uri("cells.sp");
    // (an answer without the values comes after this time)
    Live s(time_limit(10s));
    s.notify("textDocument/didOpen", open_params(uri, text));
    for (std::size_t k = 0; k <= cells; ++k) {
        const std::uint32_t line = static_cast<std::uint32_t>(2 + 3 * (k % cells));
        const std::string shown =
            text_of(s.ask("textDocument/hover", position_params(uri, line, 0)));
        EXPECT_NE(shown.find("= 1k"), std::string::npos) << k << ": " << shown;
    }
}

TEST(LspValues, HintsCanBeOffAndARequestCanBeCancelled) {
    Folder folder;
    Batch s;
    auto init = s.request("initialize",
                          R"({"initializationOptions": {"inlayHints": false, "pinNames": false}})");
    std::string uri = open_values(folder, s);
    auto hover = s.at("textDocument/hover", uri, 1, 18);
    s.notify("$/cancelRequest", R"({"id": )" + std::to_string(hover) + "}");
    Answers a = s.run();
    EXPECT_EQ(a.result(init)["capabilities"]["inlayHintProvider"], json_of("false"));
    // the request was answered once: cancelled, or with its values when the
    // evaluation was there first
    std::vector<const Value*> answers;
    for (const Value& message : a.messages()) {
        if (message["id"].natural() == hover) answers.push_back(&message);
    }
    ASSERT_EQ(answers.size(), 1u);
    bool cancelled = (*answers[0])["error"]["code"] == json_of("-32800");
    EXPECT_TRUE(cancelled || (*answers[0])["result"]["contents"].kind() == Value::Kind::Object)
        << text_of(*answers[0]);
}

// HSPICE gives a resistor under an `m=2` as the two in parallel.
TEST(LspValues, AHoverGivesTheMultiplierOnThePath) {
    const std::string deck = "* m\n.subckt cell a b\nr1 a b 2k\n.ends\nx1 1 0 cell m=2\n.end\n";
    Folder folder;
    folder.write("m.sp", deck);
    std::string uri = folder.uri("m.sp");
    Batch s;
    s.open(uri, deck);
    auto hover = s.at("textDocument/hover", uri, 2, 0);
    Answers a = s.run();
    EXPECT_EQ(values_of(a, hover), "**r1** in `x1` — resistor\n"
                                   "- `r` = 2k (2000) — `2k` at m.sp:3\n"
                                   "- on this path `m` = 2 (x1 m=2): HSPICE uses that many of "
                                   "this element in parallel");
}

// Subckts that call each other (a slip of the hand, and HSPICE rejects the
// deck): the search for the instances of a subckt ends, and the requests are
// answered.
TEST(LspValues, SubcktsThatCallEachOtherDoNotHoldUpAnAnswer) {
    // each of the eight subckts calls the next one four times, and the last
    // one calls the first
    std::string deck = "* a call cycle\n";
    for (int k = 0; k < 8; ++k) {
        deck += ".subckt c" + std::to_string(k) + " a b p=1\n";
        for (int call = 0; call < 4; ++call) {
            deck +=
                "x" + std::to_string(call) + " a b c" + std::to_string((k + 1) % 8) + " p='p*2'\n";
        }
        deck += "r1 a b 'p*1k'\n.ends\n";
    }
    deck += "xtop in out c0\n.end\n";
    Folder folder;
    folder.write("cycle.sp", deck);
    std::string uri = folder.uri("cycle.sp");
    Batch s;
    s.open(uri, deck);
    auto hover = s.at("textDocument/hover", uri, 6, 8);
    auto hints = s.request("textDocument/inlayHint", all_lines(uri));
    auto started = std::chrono::steady_clock::now();
    Answers a = s.run();
    EXPECT_LT(std::chrono::steady_clock::now() - started, time_limit(4s));
    EXPECT_EQ(a.result(hover)["contents"]["value"].kind(), Value::Kind::String);
    EXPECT_EQ(a.result(hints).kind(), Value::Kind::Array);
}

// Before a node of an X line, the name of the port that it connects: the
// nodes of an X line are known by their place only. Not where the node has
// the name of its port, and not past the ports of the subckt.
TEST(LspValues, TheNodesOfAnXLineShowTheirPorts) {
    const std::string pins = "* the nodes of X lines\n"
                             ".subckt nand a b y vdd vss\n"
                             "m1 y a n1 vss nch\n"
                             "m2 n1 b vss vss nch\n"
                             ".ends\n"
                             ".model nch nmos level=1\n"
                             "x1 in1 in2\n"
                             "+ out VDD 0 nand\n"
                             "x2 a b y nand\n"
                             "x3 p q nosuch\n"
                             ".end\n";
    Folder folder;
    std::string top = folder.uri("top.sp");
    {
        Batch s;
        s.open(top, pins);
        auto hints = s.request("textDocument/inlayHint", all_lines(top));
        Answers a = s.run();
        EXPECT_EQ(pins_of(a.result(hints)),
                  (Hints{{6, 3, "a:"}, {6, 7, "b:"}, {7, 2, "y:"}, {7, 10, "vss:"}}));
        const Value& first = a.result(hints)[0];
        EXPECT_EQ(first["kind"], json_of("2"));
        EXPECT_EQ(first["paddingRight"], json_of("true"));
    }
    // the editor can turn them off
    Batch s;
    s.request("initialize", R"({"initializationOptions": {"pinNames": false}})");
    s.open(top, pins);
    auto hints = s.request("textDocument/inlayHint", all_lines(top));
    Answers a = s.run();
    EXPECT_EQ(pins_of(a.result(hints)), Hints{});
}
