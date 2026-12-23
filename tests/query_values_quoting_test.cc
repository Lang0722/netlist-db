// Quotes and line breaks in values: a `$` inside quotes, comment and blank
// lines inside quotes or parentheses, and `+` lines.
#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <tuple>
#include <vector>

#include "query_values.h"

using namespace query_values;
using std::string;
using Lines = std::vector<string>;

namespace {

// The texts of the chain of `r` of the element at `path`, whose reason is a
// `$` inside quotes
std::vector<string> dollar_why(const Net& net, const string& path) {
    const Resolved r = param_of(net, path, "r");
    const string why = unresolved(r);
    EXPECT_TRUE(contains(why, "`$` inside quotes")) << path << ": " << why;
    EXPECT_TRUE(contains(why, "rejects the deck")) << path << ": " << why;
    std::vector<string> texts;
    for (const ChainStep& s : r.chain)
        texts.push_back(s.text);
    return texts;
}

// The reason of a text with a line that HSPICE does not join to it: a line
// inside quotes that is not a `+` line, or a `*` comment line inside open
// parentheses (see `LineBreaksInQuotes`)
void line_break_why(const Net& net, const string& path, const string& name) {
    const string why = unresolved(param_of(net, path, name));
    EXPECT_TRUE(contains(why, "a line inside quotes that is not a `+` line") &&
                contains(why, "`*` comment line inside open parentheses"))
        << path << ": " << why;
    EXPECT_TRUE(contains(why, "rejects the deck")) << path << ": " << why;
}

const char* const kDollarMore = R"(* t
.param rval=2k f(x)='x*2 $ c'
.subckt cell a b w=1
rc a b w
.ends
v1 1 0 1
r1 1 0 'f(1)*1k'
x2 2 0 cell w='rval $ c'
r3 3 0 1k tc1='0.004 $ c'
v4 4 0 pwl(0 '0.3 $ c' 1n 1)
r5 5 0 rval $ c 'x'
r6 6 0 'rval*2' $ it's a comment
+ tc1=0.004
.end
)";

const char* const kCmtlineMore = R"(* t
.param a=2k
.param q='a
* c
+ *3'
.param f(x)='x
* c
+ *4k'
.subckt cell n1 n2 w='1k
* c
+ *6'
rc n1 n2 w
.ends
v1 1 0 1
r1 1 0 q
r2 1 0 'f(1)'
x1 1 0 cell
x2 1 0 cell w='a
* c
+ *7'
r3 1 0 1k tc1='0.004
* c
+ *1'
r5 1 0 'a
* c
+ *5' r=9k
r6 1 0 a '0.004
* c
+ *1' r=5k
r7 1 0 a '0.004
+ *1' r=5k
r8 1 0 'a
* it is
+ *2' $ it's
v9 9 0 PWL(0 '0.3
* c
+ *1' 1n 1)
.end
)";

// (line 21 holds spaces and a tab)
const char* const kBlankMore = R"(* t
.param a=2k
.param f(x)='x*

+ 3k'
.subckt cell n1 n2 w='1k

+ *3'
rc n1 n2 w
.ends
v1 1 0 1
r2 1 0 'f(1)'
x1 1 0 cell
x2 1 0 cell w='a

+ *4'
r4 1 0 r='a

+ *5'
r5 1 0 'a
)"
                               "   \t\n"
                               R"(+ *6'
r6 1 0 a '0.004

+ *1' r=5k
v2 2 0 PWL(0 '0.3

+ *1' 1n 1)
r7 1 0 max(1k,
* c
+ 3k)
.param g(x)=max(x,
* c
+ 1)
r8 1 0 'g(1)*1k'
.param p=max(1k,
$ c

+ 3k)
r9 1 0 p
r10 1 0 max(1k,
+ 3k) tc1=
+ 0.004
.end
)";

} // namespace

// A `$` inside quotes is not the start of a comment: HSPICE rejects the deck
// (`rcl_quoted_dollar`: a quoted R value that goes on on a `+` line;
// `rcl_quoted_dollar_line`: a quoted `.param` value; `dollar_elem_line`: a
// quoted R value on one line; `dollar_func_body`, `dollar_override`). The value
// has no number, and the reason says so; the text keeps the `$`. A `$` outside
// quotes still starts a comment.
TEST(ValuesQuoting, DollarInQuotes) {
    Net net = load_deck("rcl_quoted_dollar");
    dollar_why(net, "r1");
    EXPECT_EQ(value(net, "r2", "r"), 3000.0);
    // the loader gives an Error for each such text, as HSPICE rejects the
    // deck
    EXPECT_EQ(error_lines(net, "quoted_dollar"), Lines{"deck.sp:4"});
    for (const auto& [name, lines] : std::vector<std::pair<string, Lines>>{
             {"rcl_quoted_dollar_line", {"deck.sp:3", "deck.sp:5"}},
             {"dollar_elem_line", {"deck.sp:4"}},
             {"dollar_func_body", {"deck.sp:2"}},
             {"dollar_override", {"deck.sp:7"}},
         }) {
        EXPECT_EQ(error_lines(load_deck(name), "quoted_dollar"), lines) << name;
    }
    net = load_deck("rcl_quoted_dollar_line");
    dollar_why(net, "r1");
    const std::vector<string> chain = dollar_why(net, "r2");
    EXPECT_NE(std::find(chain.begin(), chain.end(), "rval*2 $ c"), chain.end()) << joined(chain);
    EXPECT_TRUE(contains(unresolved(net.resolve_param("", "q").get()), "`$` inside quotes"));
    // a quoted R value on one line, a function body, an `X`-line override
    dollar_why(load_deck("dollar_elem_line"), "r1");
    dollar_why(load_deck("dollar_func_body"), "r1");
    dollar_why(load_deck("dollar_override"), "x1.rc");
    EXPECT_TRUE(contains(unresolved(param_of(load_deck("dollar_override"), "x1", "w")),
                         "`$` inside quotes"));
    // not probed: a `key=value` of an element and a source-function argument
    // follow the same rule
    TempFolder folder;
    net = load_text(folder, "dollar_more", kDollarMore);
    dollar_why(net, "r1");
    dollar_why(net, "x2.rc");
    EXPECT_TRUE(contains(unresolved(param_of(net, "r3", "tc1")), "`$` inside quotes"));
    EXPECT_TRUE(contains(unresolved(param_of(net, "v4", "dc")), "`$` inside quotes"));
    EXPECT_EQ(value(net, "r5", "r"), 2000.0);
    EXPECT_EQ(value(net, "r6", "r"), 4000.0);
    EXPECT_EQ(value(net, "r6", "tc1"), 0.004);
    // one Error for each text with a `$` inside quotes, and none for a `$`
    // comment
    EXPECT_EQ(error_lines(net, "quoted_dollar"),
              (Lines{"main.sp:2", "main.sp:8", "main.sp:9", "main.sp:10"}));
    // `$` comments that hold a `'` (deck `dollar_quote_comment`)
    EXPECT_TRUE(error_lines(load_deck("dollar_quote_comment"), "quoted_dollar").empty());
}

// A `*` comment line inside quotes: HSPICE rejects the deck (`quoted_cmtline`,
// `elem_unquoted_cmtline`: "string misses dexter quotation mark"). The value
// has no number, the reason says so, and the loader gives the Error
// `quoted_comment_line`. Outside quotes a `+` line after a `*` comment line
// goes on with the statement (deck `plus_after_cmtline`).
TEST(ValuesQuoting, CommentLineInQuotes) {
    Net net = load_deck("quoted_cmtline");
    line_break_why(net, "r7", "r");
    EXPECT_EQ(error_lines(net, "quoted_comment_line"), Lines{"deck.sp:4"});
    // the text on one line, as the engine joins the lines of a statement
    // (the reason above names the comment line)
    std::vector<string> chain;
    for (const ChainStep& s : param_of(net, "r7", "r").chain)
        chain.push_back(s.text);
    EXPECT_EQ(chain, Lines{"a *5"});
    EXPECT_EQ(value(net, "rc", "r"), 1000.0);
    // a `'` in the comment line: the parser rejects the line
    net = load_deck("elem_unquoted_cmtline");
    EXPECT_EQ(error_lines(net, "trailing_text"), Lines{"deck.sp:5"});
    EXPECT_EQ(value(net, "re", "r"), 4000.0);
    // not probed: a `.param` value, a function body, a `.subckt` default, an
    // `X`-line override, a `key=value`, a quoted value that a later `r=`
    // replaces, a quoted TC1 and a quoted source argument
    TempFolder folder;
    net = load_text(folder, "cmtline_more", kCmtlineMore);
    for (const auto& [path, name] : std::vector<std::pair<string, string>>{
             {"r1", "r"},
             {"r2", "r"},
             {"x1.rc", "r"},
             {"x2.rc", "r"},
             {"x2", "w"},
             {"r3", "tc1"},
             {"r5", "r"},
             {"r6", "tc1"},
             {"r8", "r"},
             {"v9", "dc"},
         }) {
        line_break_why(net, path, name);
    }
    EXPECT_EQ(value(net, "r3", "r"), 1000.0);
    EXPECT_EQ(value(net, "r6", "r"), 2000.0);
    // a quoted TC1 that goes on on a `+` line, with no comment line
    EXPECT_EQ(value(net, "r7", "tc1"), 0.004);
    EXPECT_EQ(error_lines(net, "quoted_comment_line"),
              (Lines{"main.sp:3", "main.sp:6", "main.sp:9", "main.sp:18", "main.sp:21",
                     "main.sp:24", "main.sp:27", "main.sp:32", "main.sp:35"}));
    EXPECT_EQ(net.summary().errors, 9u);
    // outside quotes, the `+` line after a comment line goes on with the
    // statement (deck `plus_after_cmtline`); a ` *` in an unquoted `.param`
    // value ends it (decks `unquoted_space`, `unquoted_space_val`)
    net = load_deck("plus_after_cmtline");
    EXPECT_EQ(net.summary().errors, 0u);
    EXPECT_EQ(value(net, "rp", "r"), 4000.0);
    net = load_deck("unquoted_space");
    // HSPICE rejects the deck: `rc2` names `c2`
    EXPECT_EQ(error_lines(net, "unresolved_model"), Lines{"deck.sp:10"});
    EXPECT_EQ(net.summary().errors, 1u);
    EXPECT_EQ(value(net, "rb2", "r"), 2000.0);
    EXPECT_TRUE(contains(unresolved(param_of(net, "rc2", "r")), "`c2`"));
}

// Line breaks inside quotes and parentheses (the 8b-G probes). Inside quotes, a
// line that is not a `+` line makes HSPICE reject the deck: a blank line, a
// line with only spaces and a tab, and a `$` comment line (decks
// `quoted_blank_line`, `quoted_blank_param`, `quoted_spaces_param`,
// `quoted_spaces_elem`, `quoted_dollarline_param`, `quoted_dollarline_elem`),
// as a `*` comment line does (`quoted_cmtline`). The value has no number, the
// reason says so, and the loader gives the Error `quoted_comment_line`. A `+`
// line with no text there is passed over (`quoted_plus_empty_*`). Inside open
// parentheses with no quotes, a blank line is passed over and a `*` comment
// line makes HSPICE reject the deck (`paren_blank_call`, `paren_cmtline_call`:
// the Error `paren_comment_line`), except in the argument list of a `.param`
// function and in the parentheses of a source function (`func_args_cmtline`,
// `paren_cmtline_pwl`).
TEST(ValuesQuoting, LineBreaksInQuotes) {
    for (const auto& [name, path, line] : std::vector<std::tuple<string, string, string>>{
             {"quoted_blank_line", "r7", "deck.sp:4"},
             {"quoted_blank_param", "r1", "deck.sp:3"},
             {"quoted_spaces_param", "r1", "deck.sp:3"},
             {"quoted_spaces_elem", "r1", "deck.sp:4"},
             {"quoted_dollarline_param", "r1", "deck.sp:3"},
             {"quoted_dollarline_elem", "r1", "deck.sp:4"},
         }) {
        Net net = load_deck(name);
        line_break_why(net, path, "r");
        EXPECT_EQ(error_lines(net, "quoted_comment_line"), Lines{line}) << name;
        EXPECT_EQ(net.summary().errors, 1u) << name;
        EXPECT_EQ(value(net, "rc", "r"), 1000.0) << name;
    }
    Net net = load_deck("paren_cmtline_call");
    line_break_why(net, "rp", "r");
    EXPECT_EQ(error_lines(net, "paren_comment_line"), Lines{"deck.sp:2"});
    EXPECT_EQ(net.summary().errors, 1u);
    // the forms that HSPICE accepts load with no Error (tests/hspice.py
    // compares their values)
    for (const char* name :
         {"quoted_plus_empty_param", "quoted_plus_empty_elem", "quote_tail_param",
          "quote_tail_elem", "quoted_plus_pwl", "quoted_plus_tc", "kw_value_next_line",
          "paren_plus_call", "paren_blank_call", "paren_blank_args", "func_args_plus",
          "func_args_cmtline", "paren_plus_pwl", "paren_blank_pwl", "paren_cmtline_pwl",
          "plus_after_blank", "plus_after_cmtline"}) {
        const std::vector<DiagnosticRow> d = load_deck(name).diagnostics(std::nullopt).get().items;
        EXPECT_TRUE(std::none_of(d.begin(), d.end(),
                                 [](const DiagnosticRow& x) { return x.level == "error"; }))
            << name << ": " << shown(d);
    }
    // the PWL points of a quoted argument on a `+` line (deck
    // `quoted_plus_pwl`): the text on one line, with the quoted value whole
    net = load_deck("quoted_plus_pwl");
    for (const auto& [name, want] : std::vector<std::pair<string, string>>{
             {"v1", "0 '0.3 *1' 1n 1"}, {"v2", "0 '0.3 *2' 1n 1"}}) {
        const Resolved f = param_of(net, name, "pwl");
        ASSERT_FALSE(f.chain.empty()) << name;
        EXPECT_EQ(f.chain[0].text, want) << name;
    }
    // a quoted TC2 on `+` lines (deck `quoted_plus_tc`)
    net = load_deck("quoted_plus_tc");
    for (const auto& [name, tc2] :
         std::vector<std::pair<string, double>>{{"r1", 1e-5}, {"r2", 2e-5}}) {
        approx(value(net, name, "r"), 2000.0);
        approx(value(net, name, "tc1"), 0.004);
        approx(value(net, name, "tc2"), tc2);
    }
    // the text after the closing quote is not used, and it is not TC1 (deck
    // `quote_tail_elem`: `tc1` 0)
    const ElementParams ep = load_deck("quote_tail_elem").resolve_element("r1").get();
    EXPECT_FALSE(has_param(ep, "tc1") || has_param(ep, "tc2")) << joined(names_of(ep.params));
    // the text of `r=` at the end of a line, with its value on the next `+`
    // line (deck `kw_value_next_line`)
    const Resolved r = param_of(load_deck("kw_value_next_line"), "r1", "r");
    ASSERT_FALSE(r.chain.empty());
    EXPECT_EQ(r.chain[0].text, "5k");
    EXPECT_EQ(value_of(r), 5000.0);
    // not probed: a blank line or a line with only spaces inside quotes in a
    // function body, a `.subckt` default, an `X`-line override, an `r=`
    // value, a quoted TC1 and a quoted source argument (the reviewer deck of
    // the seventh review); a `*` comment line inside parentheses in an
    // element value and a function body; a `$` comment line and a blank line
    // inside parentheses, which are passed over
    TempFolder folder;
    net = load_text(folder, "blank_more", kBlankMore);
    for (const auto& [path, name] : std::vector<std::pair<string, string>>{
             {"r2", "r"},
             {"x1.rc", "r"},
             {"x2.rc", "r"},
             {"x2", "w"},
             {"r4", "r"},
             {"r5", "r"},
             {"r6", "tc1"},
             {"v2", "dc"},
             {"r7", "r"},
             {"r8", "r"},
         }) {
        line_break_why(net, path, name);
    }
    EXPECT_EQ(value(net, "r6", "r"), 2000.0);
    EXPECT_EQ(value(net, "r9", "r"), 3000.0);
    EXPECT_EQ(value(net, "r10", "r"), 3000.0);
    EXPECT_EQ(value(net, "r10", "tc1"), 0.004);
    EXPECT_EQ(error_lines(net, "quoted_comment_line"),
              (Lines{"main.sp:3", "main.sp:6", "main.sp:14", "main.sp:17", "main.sp:20",
                     "main.sp:23", "main.sp:26"}));
    EXPECT_EQ(error_lines(net, "paren_comment_line"), (Lines{"main.sp:29", "main.sp:32"}));
    EXPECT_EQ(net.summary().errors, 9u);
}
