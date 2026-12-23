// The probe decks of scripts/hspice_kit/odd_lines: lines that a deck can hold
// by mistake. HSPICE P-2019.06 ran each deck (its `hspice.lis`).
#include "query_golden.h"

using namespace query_golden;

namespace {

Net odd_line(const std::string& deck) {
    return load(repo("scripts/hspice_kit/odd_lines/" + deck + "/deck.sp"));
}

} // namespace

// A `.lib` line with no words does not start a section: HSPICE stops on it,
// with or without an `.endl` line after it. The lines after it are read.
TEST(OddLines, BareLibIsAnErrorAndSkipsNoLine) {
    for (const char* deck : {"ol_lib_bare", "ol_lib_bare_endl"}) {
        Net net = odd_line(deck);
        const std::vector<DiagnosticRow> errors = diags_of_level(net, DiagLevel::Error);
        ASSERT_EQ(errors.size(), 1u) << deck << shown(errors);
        EXPECT_EQ(errors[0].code, "syntax_error") << deck;
        EXPECT_EQ(errors[0].loc.line, 3u) << deck;
        EXPECT_EQ(value(net, "rb", "r"), 2e3) << deck;
        EXPECT_EQ(value(net, "rc", "r"), 3e3) << deck;
    }
}

// HSPICE reads on after an `.endl` line with no section open, and gives no
// warning (`ol_endl_alone`). The Warning here must not say that it gives one.
TEST(OddLines, LoneEndlIsAWarningThatHspiceDoesNotGive) {
    Net net = odd_line("ol_endl_alone");
    EXPECT_TRUE(diags_of_level(net, DiagLevel::Error).empty());
    const std::vector<DiagnosticRow> found = of_code(all_diags(net), "unknown_command");
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found[0].level, "warning");
    EXPECT_TRUE(contains(found[0].message, "ignores it and says nothing")) << found[0].message;
    EXPECT_FALSE(contains(found[0].message, "with a warning")) << found[0].message;
    EXPECT_EQ(value(net, "rb", "r"), 2e3);
    EXPECT_EQ(value(net, "rc", "r"), 3e3);
}

// A `+` line that starts with `=` joins the word before it, as on one line:
// HSPICE reads the parameter `b=5` of `rb`, and `rb` has no value.
TEST(OddLines, ContinuedEqualsOnAResistorLine) {
    for (const char* deck : {"ol_plus_eq", "ol2_r_eq"}) {
        Net net = odd_line(deck);
        EXPECT_TRUE(diags_of_level(net, DiagLevel::Error).empty()) << deck;
        EXPECT_EQ(value(net, "rb", "b"), 5.0) << deck;
        EXPECT_EQ(unresolved(param_of(net, "rb", "r")), "the line has no value") << deck;
        EXPECT_EQ(value(net, "rc", "r"), 3e3) << deck;
    }
}

// HSPICE stops on the `X` line, in both forms
TEST(OddLines, ContinuedEqualsOnAnXLine) {
    for (const char* deck : {"ol_x_plus_eq", "ol2_x_eq"}) {
        Net net = odd_line(deck);
        EXPECT_EQ(of_code(diags_of_level(net, DiagLevel::Error), "unresolved_subckt").size(), 1u)
            << deck;
        EXPECT_EQ(value(net, "rc", "r"), 3e3) << deck;
    }
}

// A diagnostic about one word is at the line of the word, in a statement that
// goes on on `+` lines
TEST(OddLines, ADiagnosticAboutAWordIsAtItsLine) {
    TempFolder folder;
    Net net = load_text(folder, "plus_lines",
                        "* t\n"
                        ".param a=1\n"
                        "+ b=2\n"
                        "+ c={a*2}\n"
                        "M1 d g s 0 nch\n"
                        "+ w='1 $ note'\n"
                        ".subckt s p\n"
                        "+ n\n"
                        "+ p\n"
                        "R1 p n 1\n"
                        ".ends\n"
                        ".model nch nmos\n"
                        ".end\n");
    std::vector<std::pair<std::string, std::uint32_t>> found;
    for (const DiagnosticRow& d : diags_of_level(net, DiagLevel::Error)) {
        found.emplace_back(d.code, d.loc.line);
    }
    EXPECT_EQ(found, (std::vector<std::pair<std::string, std::uint32_t>>{
                         {"braces", 4}, {"quoted_dollar", 6}, {"duplicate_port", 9}}));
}

// The `;` comments of a file are one error, about the file: the elements have
// their values
TEST(OddLines, SemicolonCommentsOfAFile) {
    TempFolder folder;
    Net net = load_text(folder, "semicolons",
                        "* t\n"
                        ".param w=2 ; the width\n"
                        "R1 a b 1k ; one\n"
                        ".end\n");
    const std::vector<DiagnosticRow> errors = diags_of_level(net, DiagLevel::Error);
    ASSERT_EQ(errors.size(), 1u);
    EXPECT_EQ(errors[0].code, "semicolon_comment");
    EXPECT_EQ(errors[0].loc.line, 2u);
    EXPECT_EQ(errors[0].message.find("Line: "), std::string::npos) << errors[0].message;
}

// An element line with an error is in the answers with its nodes. Each answer
// about it, and about what is below it, says that the line has an error, and
// gives no value for what the parser did not read.
TEST(OddLines, AnElementLineWithAnError) {
    using std::string;
    TempFolder folder;
    Net net = load_text(folder, "line_with_an_error",
                        "* t\n"
                        ".subckt cell p n k=1k\n"
                        "R1 p n k\n"
                        ".ends\n"
                        "V1 a 0 dc 1 foo\n"
                        "V2 b 0 pulse(0 1 2\n"
                        "R1 a b\n"
                        "X1 a b cell k=2k > 1\n"
                        "R9 a 0 1k\n"
                        ".end\n");
    const string has_error = "has an error (diagnostic `";
    const NetInfo net_a = net.net_info("", "a", NetView::Logical, all_page()).get();
    std::vector<string> on_a;
    for (const Conn& c : net_a.connections.items) on_a.push_back(c.element);
    EXPECT_EQ(on_a, (std::vector<string>{"V1", "R1", "X1", "R9"}));

    for (const auto& [path, name] :
         {std::pair{"V2", "dc"}, std::pair{"R1", "r"}, std::pair{"X1.R1", "r"}}) {
        const ElementParams answer = net.resolve_element(path).get();
        EXPECT_TRUE(any_holds(answer.caveats, has_error)) << path;
        EXPECT_FALSE(named(answer.params, name).has_value) << path;
    }
    EXPECT_TRUE(any_holds(net.element_info("V1").get().caveats, has_error));
    EXPECT_TRUE(net.element_info("R9").get().caveats.empty());
    // One error for each of these lines
    EXPECT_EQ(diags_of_level(net, DiagLevel::Error).size(), 4u);
}
