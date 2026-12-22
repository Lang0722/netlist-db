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
