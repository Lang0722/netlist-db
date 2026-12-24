// Conditional values without quotes (`.param x=a>b?1:2`, `.param y =
// a>b?10:20`): the queries give their values and chains with the definition
// text as written, and no caveat or diagnostic that a quoted value would not
// have. HSPICE P-2019.06 reads them with no space (decks `ut_*`, `ut2_*` and
// `ut3_*` of `tests/hspice`).
#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

#include "query_kit.h"

using namespace query_kit;
using std::string;

namespace {

const char* const kDeck = "* conditionals\n"
                          ".param a=1 b=2\n"
                          ".param x=a>b?1k:2k\n"
                          ".param y = a>b?10k:20k\n"
                          ".param z=(a>b)?100:200\n"
                          ".param w=a<b?3k:4k v=5k\n"
                          ".param n=a>b?1:a<b?2:3, t=!a\n"
                          ".param q='a>b?1000:2000'\n"
                          ".param s = a==b?1:2 $ a comment\n"
                          ".param u = a<b?7:8 * 2\n"
                          ".param f=a>b?max(a,b):min(a,b)\n"
                          ".subckt sub p m k=a>b?7:8\n"
                          "r1 p m k\n"
                          ".ends\n"
                          "x1 1 0 sub\n"
                          "x2 1 0 sub k=a<b?70:80\n"
                          "x3 1 0 sub k = a<b?700:800 $ c\n"
                          "r6 1 0 r='a>b?1:2'\n"
                          "r7 1 0 r = 6k>1k tc1=0\n"
                          "r8 1 0 r=1k m = 2==1k?1:2\n"
                          "c1 1 0 c='a<b?1p:2p'\n"
                          "v1 1 0 dc='a<b?1:2'\n"
                          ".end\n";

using Plain = std::pair<double, std::vector<string>>;

// The value of `r` and the texts of its chain, and no caveat
Plain plain(const Resolved& r) {
    EXPECT_TRUE(r.caveats.empty()) << r.name << ": " << joined(r.caveats);
    EXPECT_EQ(r.unresolved, "") << r.name;
    EXPECT_TRUE(r.has_value) << r.name;
    std::vector<string> texts;
    for (const ChainStep& step : r.chain)
        texts.push_back(step.text);
    return {r.value, texts};
}

Plain param(const Net& net, const string& scope, const string& name) {
    return plain(net.resolve_param(scope, name).get());
}

Plain elem(const Net& net, const string& path, const string& name) {
    ElementParams ep = net.resolve_element(path).get();
    EXPECT_TRUE(ep.caveats.empty()) << path << ": " << joined(ep.caveats);
    for (const Resolved& r : ep.params) {
        if (r.name == name) return plain(r);
    }
    ADD_FAILURE() << path << ": no parameter " << name;
    return {};
}

// The lines of the Errors `trailing_text`
std::vector<std::uint32_t> trailing_text_lines(const Net& net) {
    return lines_of(with_code(net, "trailing_text"));
}

} // namespace

TEST(Conditionals, ValuesChainsAndNoCaveats) {
    TempFolder folder;
    Net net = load_text(folder, "conditionals", kDeck);
    EXPECT_EQ(codes_of(all_diags(net)), std::vector<string>{"title_line"});
    const std::vector<std::pair<string, Plain>> params = {
        {"x", {2e3, {"a>b?1k:2k", "1", "2"}}},
        {"y", {2e4, {"a>b?10k:20k", "1", "2"}}},
        {"z", {200.0, {"(a>b)?100:200", "1", "2"}}},
        {"w", {3e3, {"a<b?3k:4k", "1", "2"}}},
        {"v", {5e3, {"5k"}}},
        {"n", {2.0, {"a>b?1:a<b?2:3", "1", "2"}}},
        {"t", {0.0, {"!a", "1"}}},
        {"q", {2e3, {"a>b?1000:2000", "1", "2"}}},
        {"s", {2.0, {"a==b?1:2", "1", "2"}}},
        // ` * 2` after an unquoted `.param` value is a comment (deck
        // `unquoted_space_val`)
        {"u", {7.0, {"a<b?7:8", "1", "2"}}},
        {"f", {1.0, {"a>b?max(a,b):min(a,b)", "1", "2"}}},
    };
    for (const auto& [name, want] : params)
        EXPECT_EQ(param(net, "", name), want) << name;
    EXPECT_EQ(param(net, "x1", "k"), Plain(8.0, {"a>b?7:8", "1", "2"}));
    EXPECT_EQ(param(net, "x2", "k"), Plain(70.0, {"a<b?70:80", "1", "2"}));
    const std::vector<string> x3 = {"a<b?700:800", "1", "2"};
    EXPECT_EQ(param(net, "x3", "k"), Plain(700.0, x3));
    EXPECT_EQ(elem(net, "x3", "k"), Plain(700.0, x3));
    EXPECT_EQ(elem(net, "x3.r1", "r"), Plain(700.0, {"k", "a<b?700:800", "1", "2"}));
    // an element line other than `X` reads a conditional in quotes, and a
    // word that starts with a number as that number (deck `ut3_r_number`)
    EXPECT_EQ(elem(net, "r6", "r"), Plain(2.0, {"a>b?1:2", "1", "2"}));
    EXPECT_EQ(elem(net, "r7", "r").first, 6e3);
    EXPECT_EQ(elem(net, "r7", "tc1"), Plain(0.0, {"0"}));
    EXPECT_EQ(elem(net, "c1", "c"), Plain(1e-12, {"a<b?1p:2p", "1", "2"}));
    EXPECT_EQ(elem(net, "v1", "dc"), Plain(1.0, {"a<b?1:2", "1", "2"}));
}

// The `==` of a conditional is not a `key=`: the `r=1k` of `r8` keeps its
// text as written, and `m` is the number at its start.
TEST(Conditionals, EqualityIsNotAKey) {
    TempFolder folder;
    Net net = load_text(folder, "conditionals_eq", kDeck);
    EXPECT_EQ(elem(net, "r8", "r"), Plain(1e3, {"1k"}));
    EXPECT_EQ(elem(net, "r8", "m").first, 2.0);
}

// On an element line other than `X`, HSPICE reads a conditional value
// without quotes as one word: a name that is not defined (decks `ut2_r_key`,
// `f24_hx_60`, `ut2_m_names_paren`), so it stops, or the number at its start
// (`ut3_r_number`, `f24_hx_53`, `f24_hx_54`, `f24_hx_59`). The engine gives
// the Error `trailing_text` for the first, and the answers say that the line
// has an error.
TEST(Conditionals, ElementLinesReadOneWord) {
    TempFolder folder;
    Net net = load_text(folder, "conditionals_elements",
                        "* element lines\n"
                        ".param a=1 b=2 k=2u j=3u\n"
                        ".model nch nmos level=54\n"
                        "rx 1 0 r=a<b?1k:2k\n"
                        "m1 d g 0 0 nch l=1u w=k?j:1\n"
                        "m2 d g 0 0 nch l=1u w=(k>j)?j:k\n"
                        "r3 1 0 r=2k<3k?4k:5k\n"
                        "r4 1 0 r=6k>1k\n"
                        "m4 d g 0 0 nch l=1u w=2<3\n"
                        "m5 d g 0 0 nch l=1u w=2>3\n"
                        "m6 d g 0 0 nch l=1u w=2?3:4\n"
                        ".end\n");
    EXPECT_EQ(trailing_text_lines(net), (std::vector<std::uint32_t>{4, 5, 6}));
    for (const char* path : {"rx", "m1", "m2"}) {
        const ElementParams answer = net.resolve_element(path).get();
        EXPECT_TRUE(any_holds(answer.caveats, "has an error (diagnostic `trailing_text`)"))
            << path;
    }
    EXPECT_EQ(elem(net, "r3", "r").first, 2e3);
    EXPECT_EQ(elem(net, "r4", "r").first, 6e3);
    for (const char* path : {"m4", "m5", "m6"})
        EXPECT_EQ(elem(net, path, "w").first, 2.0) << path;
}

// A text that is not a conditional as a whole is a load error, and the value
// before it is not used. An operator after a space is such a text: HSPICE
// rejects it (decks `ut_space_all`, `ut_paren_cond`, `ut2_ge_space`,
// `ut3_x_space`). `.param ne = c != d` gives `c` (`ut3_ne_space`).
TEST(Conditionals, TextsThatStayErrors) {
    TempFolder folder;
    Net net = load_text(folder, "conditionals_errors",
                        "* errors\n"
                        ".param a=1 b=2 c=3 d=4\n"
                        ".param e1 = a > b ? c * 2 : d\n"
                        ".param e2 = a > b ?\n"
                        "+ 10 : 20\n"
                        ".param e3=a>b?'x':d\n"
                        ".param e4 = c >= d\n"
                        ".param e5 = a > b ? 1k : 2k\n"
                        ".param e6 = (a < b) ? 3k : 4k\n"
                        ".subckt cell n1 n2 k=1k\n"
                        "rc n1 n2 k\n"
                        ".ends\n"
                        "x3 1 0 cell k = a > b ? 7k : 8k\n"
                        ".param ne = c != d\n"
                        "r4 n1 n2 r=a<b?1k:2k tc1=0.1\n"
                        ".end\n");
    EXPECT_EQ(trailing_text_lines(net), (std::vector<std::uint32_t>{3, 4, 6, 7, 8, 9, 13, 15}));
    for (const char* name : {"e1", "e2", "e3", "e4", "e5", "e6"}) {
        EXPECT_FALSE(net.resolve_param("", name).ok) << name;
    }
    // (not the `a` before the ` > b`, and not the default of `k`)
    for (const auto& [path, name] :
         {std::pair{"x3", "k"}, std::pair{"x3.rc", "r"}, std::pair{"r4", "r"}}) {
        const Resolved value = named(net.resolve_element(path).get().params, name);
        EXPECT_FALSE(value.has_value) << path;
        EXPECT_TRUE(contains(value.unresolved, "the text after it does not read"))
            << path << ": " << value.unresolved;
    }
    EXPECT_EQ(named(net.resolve_element("r4").get().params, "tc1").value, 0.1);
    EXPECT_EQ(param(net, "", "ne"), Plain(3.0, {"c", "3"}));
}

// A comparison in the `?` part of a conditional value without quotes is an
// error, and the parameter has no value: HSPICE rejects
// `y=a<b?c>d?4k:5k:6k` and `y=a<b?c>d:6` (decks `ut2_nested_nospace`,
// `ut3_then_compare`). It reads a conditional with no comparison there, and
// one in parentheses (`ut3_then_nested_q`, `ut2_nested_then_paren`).
TEST(Conditionals, NoComparisonInAQuestionPart) {
    TempFolder folder;
    Net net = load_text(folder, "conditionals_question_part",
                        "* question part\n"
                        ".param a=1 b=2 c=3 d=4 e=1\n"
                        ".param y1=a<b?c>d?4k:5k:6k\n"
                        ".param y2=a<b?c>d:6\n"
                        ".param y3=a<b?e?4k:5k:6k\n"
                        ".param y4=a<b?(c>d?4k:5k):6k\n"
                        ".end\n");
    EXPECT_EQ(trailing_text_lines(net), (std::vector<std::uint32_t>{3, 4}));
    for (const char* name : {"y1", "y2"})
        EXPECT_FALSE(net.resolve_param("", name).ok) << name;
    EXPECT_EQ(param(net, "", "y3").first, 4e3);
    EXPECT_EQ(param(net, "", "y4").first, 5e3);
}

// The diagnostic of a condition is at its own `.if` line: line 5 has the
// same text, in a branch that is not active
TEST(Conditionals, TheIfThatCannotBeComputed) {
    TempFolder folder;
    const Net net = load_text(folder, "same_condition",
                              "* t\n.subckt s a\n.param k=2\n.if (k == 1)\n.if (nodef > 1)\n"
                              "r1 a 0 1\n.endif\n.endif\n.if (nodef > 1)\nr2 a 0 1\n.endif\n"
                              ".if (nodef > 1)\nr3 a 0 1\n.endif\n.ends\nx1 a s\n.end\n");
    std::vector<std::uint32_t> lines;
    for (const DiagnosticRow& row : all_diags(net)) {
        if (row.code == "if_condition") lines.push_back(row.loc.line);
    }
    EXPECT_EQ(lines, (std::vector<std::uint32_t>{9, 12}));
}
