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
    EXPECT_TRUE(contains(found[0].message, "ol_endl_alone")) << found[0].message;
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
