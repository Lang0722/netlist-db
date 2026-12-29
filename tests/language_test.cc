// The language of an editor without a parse: the places of a file as it is
// written (the `\` joins), the folds of a text, and the split of a long file.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "editor/places.h"
#include "language/folds.h"
#include "language/split.h"
#include "language/statements.h"
#include "spice/text.h"

using std::string;
using std::string_view;
using namespace spice;
using namespace spice::language;
using editor::File;
using editor::TextPlace;

namespace {

// The tables of a file over `text` as the parser reads it, with the lines of
// the file before it: the file views the text that it holds
struct Parsed : File {
    string held;

    Parsed(const string& written, std::uint32_t base) {
        DecodedText decoded = decode_text(written);
        held = std::move(decoded.text);
        text = held;
        joins = std::move(decoded.joins);
        line_starts = editor::line_starts(held);
        base_line = base;
    }
    Parsed(const Parsed&) = delete;
    Parsed& operator=(const Parsed&) = delete;
};

Parsed parsed(const string& text, std::uint32_t base_line = 0) { return Parsed(text, base_line); }

bool same(TextPlace place, std::uint32_t line, std::size_t column) {
    return place.line == line && place.column == column;
}

std::size_t offset(const File& file, std::uint32_t line, std::size_t column) {
    return editor::offset_of(file, {line, column}).value_or(string::npos);
}

} // namespace

// The parser joins the lines; a place of the joined line is on its own line.
TEST(TextPlaces, APlaceOfAJoinedLineIsOnItsOwnLine) {
    const Parsed file = parsed("r0 a b 1\nx1 in out \\\n  inv wn=2u \\\n+ m=2\nr9 a b 1\n");
    EXPECT_EQ(file.text, "r0 a b 1\nx1 in out    inv wn=2u   m=2\n\n\nr9 a b 1\n");
    const std::size_t inv = file.text.find("inv");
    const std::size_t m = file.text.find("m=2");
    EXPECT_TRUE(same(editor::place_of(file, inv), 2, 2));
    EXPECT_TRUE(same(editor::place_of(file, inv + 3), 2, 5));
    EXPECT_TRUE(same(editor::place_of(file, m), 3, 2));
    EXPECT_TRUE(same(editor::place_of(file, file.text.find("in out")), 1, 3));
    // the space that a `\` leaves is at the end of the line before it
    EXPECT_TRUE(same(editor::place_of(file, file.text.find("out ") + 4), 1, 10));
    // the line break of the joined line is at the end of its last line
    EXPECT_TRUE(same(editor::place_of(file, m + 3), 3, 5));
    // the lines around are as written
    EXPECT_TRUE(same(editor::place_of(file, 3), 0, 3));
    EXPECT_TRUE(same(editor::place_of(file, file.text.find("r9")), 4, 0));
    // and back: on the piece, before it (the `+`) and after it (the `\`)
    EXPECT_EQ(offset(file, 2, 2), inv);
    EXPECT_EQ(offset(file, 2, 0), inv - 2);
    EXPECT_EQ(offset(file, 2, 13), inv + string_view("inv wn=2u ").size());
    EXPECT_EQ(offset(file, 3, 0), m - 1);
    EXPECT_EQ(offset(file, 3, 3), m + 1);
    EXPECT_EQ(offset(file, 1, 3), file.text.find("in out"));
    EXPECT_EQ(offset(file, 0, 3), 3u);
    EXPECT_EQ(offset(file, 0, 99), 8u);
    EXPECT_EQ(offset(file, 4, 0), file.text.find("r9"));
    EXPECT_EQ(offset(file, 6, 0), string::npos);
    // the lines as written, to count the columns of an editor in them
    EXPECT_EQ(editor::written_line(file, 2).value_or("?"), "  inv wn=2u \\");
    EXPECT_EQ(editor::written_line(file, 4).value_or("?"), "r9 a b 1");
    EXPECT_FALSE(editor::written_line(file, 6));
    EXPECT_EQ(editor::end_line(file), 6u);
}

// `\\` joins with no space; columns count bytes; a `.lib` section starts
// after the lines of its file before it.
TEST(TextPlaces, ADoubleBackslashAndWideCharacters) {
    const Parsed file = parsed(".param \xC2\xB5\xF0\x9D\x84\x9Ep='1+\\\\\r\n   2'\r\n", 5);
    EXPECT_EQ(file.text, ".param \xC2\xB5\xF0\x9D\x84\x9Ep='1+2'\r\n\n");
    const std::size_t two = file.text.find("2'");
    EXPECT_TRUE(same(editor::place_of(file, two), 6, 3));
    EXPECT_EQ(offset(file, 6, 4), two + 1);
    EXPECT_TRUE(same(editor::place_of(file, file.text.find("p=")), 5, 13));
    EXPECT_EQ(offset(file, 5, 13), file.text.find("p="));
    EXPECT_EQ(offset(file, 4, 0), string::npos);
    EXPECT_EQ(editor::written_line(file, 6).value_or("?"), "   2'");
    // (a line break of two bytes is no part of the line)
    EXPECT_EQ(editor::written_line(file, 5).value_or("?"),
              ".param \xC2\xB5\xF0\x9D\x84\x9Ep='1+\\\\");
}

TEST(TextPlaces, ATextWithNoJoinHasNoPieces) {
    EXPECT_TRUE(parsed("r1 a b 1 $ a \\ in a comment\n* c \\\nr2 a b 2\n").joins.pieces.empty());
    EXPECT_TRUE(parsed("r1 a b 1\n").joins.pieces.empty());
    const Parsed file = parsed("r1 a b 1\r\nr2 a b 2");
    EXPECT_EQ(offset(file, 0, 99), 8u);
    EXPECT_EQ(editor::written_line(file, 1).value_or("?"), "r2 a b 2");
}

namespace {

// Each fold: its lines, its kind and its depth
using Folds = std::vector<std::tuple<std::uint32_t, std::uint32_t, FoldKind, std::uint32_t>>;

Folds lines(const string& text) {
    Folds all;
    for (const Fold& fold : folds_of(text)) {
        all.emplace_back(fold.start, fold.end, fold.kind, fold.depth);
    }
    return all;
}

constexpr FoldKind kBlock = FoldKind::Block;
constexpr FoldKind kStatement = FoldKind::Statement;
constexpr FoldKind kComment = FoldKind::Comment;

} // namespace

TEST(Folds, BlocksStatementsAndCommentsFold) {
    const string text = "* title\n"
                        "* more\n"
                        ".SUBCKT inv a y\n"
                        "m1 y a 0 0 nch\n"
                        "+ w=1u\n"
                        "* note\n"
                        "+ l=1u\n"
                        ".if (a)\n"
                        "r1 a y 1\n"
                        ".else\n"
                        "r1 a y 2\n"
                        "r2 a y 2\n"
                        ".endif\n"
                        ".ends\n"
                        ".lib tt\n"
                        ".param p=1\n"
                        ".endl\n"
                        ".lib 'x.lib' tt\n"
                        "x1 a\n"
                        "+ y inv\n";
    EXPECT_EQ(lines(text), (Folds{{0, 1, kComment, 0},
                                  {2, 12, kBlock, 0},
                                  {3, 6, kStatement, 0},
                                  {7, 8, kBlock, 1},
                                  {9, 11, kBlock, 1},
                                  {14, 15, kBlock, 0},
                                  {18, 19, kStatement, 0}}));
}

TEST(Folds, ALineStartsOneFold) {
    EXPECT_EQ(lines(".data d a\n+ 1\n+ 2\n.enddata\n"), (Folds{{0, 2, kBlock, 0}}));
    EXPECT_EQ(lines(".subckt inv a\n+ y\nr1 a y 1\n.ends\n"), (Folds{{0, 2, kBlock, 0}}));
}

// HSPICE refuses an `.alter` inside a subckt: it opens no run there.
TEST(Folds, OpenBlocksEndWithTheText) {
    EXPECT_EQ(lines(".subckt a\n.if (x)\nr1 a b 1\n.alter\nr1 a b 2\n"),
              (Folds{{0, 4, kBlock, 0}, {1, 4, kBlock, 1}}));
    EXPECT_EQ(lines("r1 a b 1\n.alter\nr1 a b 2\n.alter\nr1 a b 3\n.end\n"),
              (Folds{{1, 2, kBlock, 0}, {3, 4, kBlock, 0}}));
}

// The parser's lines: a `\` joins the next line to the statement, `//`
// starts a comment, a lone CR ends a line, and the rows of a `.data` block
// and of a `.prot freelib` block are no statements.
TEST(Folds, TheLinesAreThoseOfTheParser) {
    EXPECT_EQ(lines("x1 a \\\nb inv\nr1 a b 1\n"), (Folds{{0, 1, kStatement, 0}}));
    EXPECT_EQ(lines("// one\n// two\nr1 a b 1\r* three\r* four\r"),
              (Folds{{0, 1, kComment, 0}, {3, 4, kComment, 0}}));
    EXPECT_EQ(lines(".data d a\n1\n+ 2\n* x\n* y\n.enddata\n"), (Folds{{0, 4, kBlock, 0}}));
    EXPECT_EQ(lines(".prot freelib\n.subckt\n.ends\nr1\n+ 2\n.unprot\n"),
              (Folds{{0, 4, kBlock, 0}}));
    // a `.unprot` line that is encrypted too: one statement, up to the next command
    EXPECT_EQ(lines(".subckt a\n.prot freelib\nr1\n+ 2\n.ends\nr1 a b 1\n"),
              (Folds{{0, 3, kBlock, 0}, {1, 3, kStatement, 0}}));
    // a `.data` with no `.enddata` is one statement, up to the next command
    EXPECT_EQ(lines(".data d a\n1\n2\n.op\nr1 a b 1\n"), (Folds{{0, 2, kStatement, 0}}));
    // the first `.endl` ends a section, which holds no other
    EXPECT_EQ(lines(".lib a\n.lib b\nr1 a b 1\n.endl\n.endl\n"), (Folds{{0, 2, kBlock, 0}}));
}

namespace {

// Three subckts, each with a statement of two lines; in the last one an `.if`
// block, and before it a statement of three lines and a comment of two.
const char* const kLong = ".subckt a p\n"
                          "r1 p 0\n"
                          "+ 1\n"
                          ".ends\n"
                          ".subckt b p\n"
                          "r1 p 0\n"
                          "+ 1\n"
                          ".ends\n"
                          "* note\n"
                          "* more\n"
                          "c9 p 0\n"
                          "+ 1p\n"
                          "+ ic=0\n"
                          ".subckt c p\n"
                          ".if (x)\n"
                          "r1 p 0\n"
                          "+ 1\n"
                          ".endif\n"
                          ".ends\n";

std::vector<std::uint32_t> starts(std::size_t limit) {
    std::vector<std::uint32_t> found;
    for (const Fold& fold : within(folds_of(kLong), limit)) found.push_back(fold.start);
    std::sort(found.begin(), found.end());
    return found;
}

} // namespace

TEST(Folds, ALimitKeepsTheFoldsThatHideTheMost) {
    using Starts = std::vector<std::uint32_t>;
    // all of them
    EXPECT_EQ(starts(9), (Starts{0, 1, 4, 5, 8, 10, 13, 14, 15}));
    // the blocks first: the subckts of the whole text, then the `.if` inside one
    EXPECT_EQ(starts(3), (Starts{0, 4, 13}));
    EXPECT_EQ(starts(4), (Starts{0, 4, 13, 14}));
    // blocks of one depth that are too many: the first of the text
    EXPECT_EQ(starts(2), (Starts{0, 4}));
    // then the statement of three lines; the statements and the comment of
    // two lines are four: all of them, or none
    EXPECT_EQ(starts(5), (Starts{0, 4, 10, 13, 14}));
    EXPECT_EQ(starts(8), (Starts{0, 4, 10, 13, 14}));
}

// The statements and the blocks that the folds and the split read
TEST(Statements, EachWithItsLinesAndItsBlock) {
    const TextStatements read = read_statements("* c\n\n.subckt a p\nr1 p 0 \\\n 1\n+ tc=1\n"
                                                ".ends\n.lib tt\n.endl\n");
    ASSERT_EQ(read.statements.size(), 5u);
    const Statement& subckt = read.statements[0];
    EXPECT_EQ(subckt.lead, 0u);
    EXPECT_EQ(subckt.first, 2u);
    EXPECT_EQ(subckt.command, "subckt");
    EXPECT_EQ(subckt.opens, Block::Subckt);
    const Statement& r1 = read.statements[1];
    EXPECT_EQ(r1.first, 3u);
    EXPECT_EQ(r1.last, 5u);
    EXPECT_EQ(r1.command, "");
    EXPECT_EQ(read.statements[2].closes, Block::Subckt);
    EXPECT_EQ(read.statements[3].opens, Block::Lib);
    EXPECT_EQ(read.statements[4].closes, Block::Lib);
    EXPECT_EQ(read.comments, std::vector<std::uint32_t>{0});
    EXPECT_EQ(read.last_line, 8u);
}

// A `.lib` line opens a section only in the parser's form: one word not in
// quotes, or none. A call that does not parse opens nothing.
TEST(Statements, ALibLineOpensASectionAsTheParserReadsIt) {
    const TextStatements read = read_statements("* t\n.lib \"m.lib\" \"tt\"\n.lib \"m.lib\"\n"
                                                ".lib ff\n.endl\n.lib\n.endl\n");
    ASSERT_EQ(read.statements.size(), 6u);
    EXPECT_EQ(read.statements[0].opens, Block::None);
    EXPECT_EQ(read.statements[1].opens, Block::None);
    EXPECT_EQ(read.statements[2].opens, Block::Lib);
    EXPECT_EQ(read.statements[3].closes, Block::Lib);
    // A bare `.lib` opens none (HSPICE rejects it: `ol_lib_bare_endl`)
    EXPECT_EQ(read.statements[4].opens, Block::None);
    EXPECT_EQ(read.statements[5].closes, Block::None);
}

// The parser reads a `.variation` block as one statement, so its lines are one
TEST(Statements, AVariationBlockIsOneStatement) {
    const TextStatements read = read_statements("t\n.variation\n.global_variation\n"
                                                "parameter a=1\n.end_global_variation\n"
                                                ".end_variation\nr1 a b 1\n");
    ASSERT_EQ(read.statements.size(), 3u);
    EXPECT_EQ(read.statements[1].command, "variation");
    EXPECT_EQ(read.statements[1].first, 1u);
    EXPECT_EQ(read.statements[1].last, 5u);
    EXPECT_EQ(read.statements[2].first, 6u);
    // So is a `.control` block
    const TextStatements control = read_statements("t\n.control\nrun\nop\n.endc\nr1 a b 1\n");
    ASSERT_EQ(control.statements.size(), 3u);
    EXPECT_EQ(control.statements[1].last, 4u);
}

namespace {

SplitSize lines_limit(std::size_t lines) { return {static_cast<std::size_t>(-1), lines}; }

// The files of a copy, by name
using Files = std::map<string, string>;

Files files_of(const SplitPlan& plan) {
    Files files;
    for (const SplitFile& file : plan.files) files[file.name] = file.text;
    return files;
}

// The copy of `text`, as `big.sp`
SplitPlan copy(const string& text, SplitSize limit) {
    return split_plan("big.sp", "big.sp", text, limit);
}

// The file `name` with each `.include` line that the split wrote replaced by
// its file, and without the comment lines of the split
string joined(const Files& files, const string& name) {
    string out;
    string_view text = files.at(name);
    while (!text.empty()) {
        std::size_t end = text.find('\n');
        end = end == string_view::npos ? text.size() : end + 1;
        string_view line = text.substr(0, end);
        text.remove_prefix(end);
        const string_view include = ".include 'big.split.";
        if (line.substr(0, include.size()) == include) {
            string part(line.substr(include.size(), line.size() - include.size() - 2));
            out += joined(files, "big.split." + part);
        } else if (line.substr(0, 12) != "* big.split." &&
                   line != "* The parts are read in this order.\n") {
            out += line;
        }
    }
    return out;
}

const char* const kDeck = "a title\n"
                          "* about r1\n"
                          "r1 a b 1\n"
                          "+ tc1=0\n"
                          ".subckt inv a y\n"
                          "* the devices\n"
                          "m1 y a 0 0 nch\n"
                          "+ w=1u\n"
                          "* a note inside the statement\n"
                          "+ l=1u\n"
                          "m2 y a 1 1 pch\n"
                          ".subckt deep p\n"
                          "r1 p 0 1\n"
                          ".ends\n"
                          "x1 a deep\n"
                          ".ends inv\n"
                          ".lib tt\n"
                          ".param p=1\n"
                          ".param q=2\n"
                          ".param r=3\n"
                          ".endl\n"
                          ".if (p)\n"
                          "r2 a b 2\n"
                          ".else\n"
                          "r2 a b 3\n"
                          ".endif\n"
                          ".data d a b\n"
                          "1 2\n"
                          "3 4\n"
                          ".enddata\n"
                          "r3 a b path\\\n"
                          "to\n"
                          "r4 a b 4\n"
                          ".alter\n"
                          "r4 a b 5\n"
                          ".end\n";

string windows(string text) {
    string out;
    for (char c : text) {
        if (c == '\n') out.push_back('\r');
        out.push_back(c);
    }
    return out;
}

std::vector<std::pair<std::size_t, std::size_t>> whole(const SplitPlan& plan) {
    std::vector<std::pair<std::size_t, std::size_t>> found;
    for (const SplitLong& piece : plan.long_pieces) {
        found.emplace_back(piece.line, piece.size.lines);
    }
    return found;
}

bool a_file_ends_with(const Files& files, string_view end) {
    for (const auto& file : files) {
        if (file.second.size() >= end.size() &&
            file.second.compare(file.second.size() - end.size(), end.size(), end) == 0) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST(Split, TheCopyIsTheTextWithIncludes) {
    for (std::size_t count = 1; count < 36; ++count) { // (the deck has 36 lines)
        for (const string& text : {string(kDeck), windows(kDeck)}) {
            SCOPED_TRACE(count);
            EXPECT_EQ(joined(files_of(copy(text, lines_limit(count))), "big.split.sp"), text);
        }
    }
}

TEST(Split, EachByteOfTheTextIsInOneFile) {
    // (also bytes that are not UTF-8, a lone CR, and a last line that does
    // not end)
    string text = kDeck;
    text[2] = '\xE9';
    text += "* caf\xE9\rr9 a b 1";
    for (std::size_t count = 1; count < 36; ++count) { // (the deck has 36 lines)
        SCOPED_TRACE(count);
        SplitPlan plan = copy(text, lines_limit(count));
        std::size_t held = 0;
        for (const SplitFile& file : plan.files) held += file.size.bytes;
        EXPECT_EQ(held, text.size());
        EXPECT_EQ(plan.files[0].text.rfind("a \xE9itle\n* big.split.sp: ", 0), 0u);
        EXPECT_EQ(joined(files_of(plan), "big.split.sp"), text);
    }
}

TEST(Split, APartHoldsAtMostTheLimit) {
    SplitPlan plan = copy(kDeck, lines_limit(4));
    for (std::size_t file = 1; file < plan.files.size(); ++file) {
        bool is_long = false;
        for (const SplitLong& piece : plan.long_pieces) is_long |= piece.file == file;
        EXPECT_TRUE(plan.files[file].size.lines <= 4 || is_long) << plan.files[file].name;
    }
}

TEST(Split, AStatementStaysInOnePart) {
    // each part starts with its comment line; then a statement starts
    Files files = files_of(copy(kDeck, lines_limit(1)));
    for (const auto& file : files) {
        if (file.first == "big.split.sp") continue;
        string_view text = file.second;
        string_view second = text.substr(text.find('\n') + 1);
        EXPECT_TRUE(second.empty() || (second[0] != '+' && second.substr(0, 3) != "to\n"))
            << file.second;
    }
    // `r1` with its comment and its `+` line, `r3` with its joined line
    EXPECT_TRUE(a_file_ends_with(files, "\n* about r1\nr1 a b 1\n+ tc1=0\n"));
    EXPECT_TRUE(a_file_ends_with(files, "\nr3 a b path\\\nto\n"));
}

TEST(Split, TheTopFileHoldsWhatIsAroundTheParts) {
    // the subckt `inv` has 11 lines: it is split; `deep` inside it is short
    SplitPlan plan = copy(kDeck, lines_limit(6));
    Files files = files_of(plan);
    EXPECT_EQ(files["big.split.sp"],
              "a title\n"
              "* big.split.sp: big.sp in 7 parts that an editor takes (`netlist-lsp split`).\n"
              "* The parts are read in this order.\n"
              ".include 'big.split.001.sp'\n"
              ".subckt inv a y\n"
              ".include 'big.split.002.sp'\n"
              ".include 'big.split.003.sp'\n"
              ".ends inv\n"
              ".lib tt\n"
              ".include 'big.split.004.sp'\n"
              ".endl\n"
              ".include 'big.split.005.sp'\n"
              ".include 'big.split.006.sp'\n"
              ".include 'big.split.007.sp'\n"
              ".alter\n"
              "r4 a b 5\n"
              ".end\n");
    EXPECT_EQ(files["big.split.003.sp"],
              "* big.split.003.sp: a part of big.sp, which big.split.sp includes with the "
              "other parts\n"
              ".subckt deep p\n"
              "r1 p 0 1\n"
              ".ends\n"
              "x1 a deep\n");
    EXPECT_TRUE(plan.long_pieces.empty());
}

TEST(Split, ASectionStaysInTheTopFileAlsoWhenItIsShort) {
    // (a `.lib` call looks for the section in the file that it names)
    string top = files_of(copy(kDeck, lines_limit(30)))["big.split.sp"];
    EXPECT_NE(top.find("\n.lib tt\n.include 'big.split.002.sp'\n.endl\n"), string::npos) << top;
    EXPECT_EQ(top.find(".subckt"), string::npos) << top;
}

TEST(Split, WhatCannotBeSplitStaysWhole) {
    SplitPlan plan = copy(kDeck, lines_limit(3));
    // the statement `m1` with its comments (5 lines), the `.if` block (5
    // lines) and the `.data` block (4 lines)
    using Whole = std::vector<std::pair<std::size_t, std::size_t>>;
    EXPECT_EQ(whole(plan), (Whole{{6, 5}, {22, 5}, {27, 4}}));
    const string& data = plan.files[plan.long_pieces[2].file].text;
    const string end = "sp includes with the other parts\n.data d a b\n1 2\n3 4\n.enddata\n";
    EXPECT_EQ(data.substr(data.size() - end.size()), end);
}

TEST(Split, ABlockThatIsNotClosedStaysWhole) {
    const string text = "t\n.subckt a p\nr1 p 0 1\nr2 p 0 1\n.if (x)\nr3 p 0 1\nr6 p 0 1\n"
                        ".ends\nr4 a b 1\n.subckt b p\nr5 p 0 1\nr7 p 0 1\n";
    SplitPlan plan = copy(text, lines_limit(2));
    Files files = files_of(plan);
    EXPECT_EQ(joined(files, "big.split.sp"), text);
    // `.subckt a` is closed and split; its `.if` and `.subckt b` are whole
    using Whole = std::vector<std::pair<std::size_t, std::size_t>>;
    EXPECT_EQ(whole(plan), (Whole{{5, 3}, {10, 3}}));
    EXPECT_TRUE(a_file_ends_with(files, "\n.if (x)\nr3 p 0 1\nr6 p 0 1\n"));
}

// A `.variation` block is one statement of the parser: no part holds a piece
// of it, which the parser would read as a block with no `.end_variation`
TEST(Split, AVariationBlockStaysWhole) {
    const string text = "t\nr1 a b 1\n.variation\n.global_variation\nparameter a=1\n"
                        "nmos nch vth0=a\n.end_global_variation\n.end_variation\nr2 a b 1\n";
    SplitPlan plan = copy(text, lines_limit(2));
    Files files = files_of(plan);
    EXPECT_EQ(joined(files, "big.split.sp"), text);
    using Whole = std::vector<std::pair<std::size_t, std::size_t>>;
    EXPECT_EQ(whole(plan), (Whole{{3, 6}})); // (lines from 1)
    EXPECT_TRUE(a_file_ends_with(files, "\n.variation\n.global_variation\nparameter a=1\n"
                                        "nmos nch vth0=a\n.end_global_variation\n"
                                        ".end_variation\n"));
}

// A library loaded directly has no title line: its first statement can go to
// a part. Any other line 1 is the title, which stays (also a `.if`, which
// HSPICE does not read there).
TEST(Split, ALibraryKeepsItsFirstLineInAPart) {
    const string text = ".subckt a p\nr1 p 0 1\n.ends\n.subckt b p\nr1 p 0 1\n.ends\n";
    Files files = files_of(copy(text, lines_limit(3)));
    EXPECT_EQ(files["big.split.sp"].rfind("* big.split.sp: ", 0), 0u);
    EXPECT_TRUE(a_file_ends_with(files, "\n.subckt a p\nr1 p 0 1\n.ends\n"));
    EXPECT_EQ(joined(files, "big.split.sp"), text);

    const string title = ".if (x)\nr1 p 0 1\nr2 p 0 1\nr3 p 0 1\n";
    files = files_of(copy(title, lines_limit(2)));
    EXPECT_EQ(files["big.split.sp"].rfind(".if (x)\n* big.split.sp: ", 0), 0u);
}

TEST(Split, TheNamesOfTheCopy) {
    EXPECT_TRUE(is_split_file("big.sp", "big.split.sp"));
    EXPECT_TRUE(is_split_file("big.sp", "big.split.1234.sp"));
    EXPECT_FALSE(is_split_file("big.sp", "big.sp"));
    EXPECT_FALSE(is_split_file("big.sp", "big.split.old.sp"));
    EXPECT_FALSE(is_split_file("big.sp", "big.split..sp"));
    SplitPlan plan = split_plan("netlist", "netlist", "* t\nr1 a b 1\nr2 a b 2\n", lines_limit(1));
    ASSERT_EQ(plan.files.size(), 3u);
    EXPECT_EQ(plan.files[0].name, "netlist.split");
    EXPECT_EQ(plan.files[1].name, "netlist.split.001");
    EXPECT_TRUE(is_split_file("netlist", "netlist.split.001"));
}

TEST(Split, APartNamesTheFileThatIncludesIt) {
    EXPECT_EQ(split_top("big.split.004.sp"), "big.split.sp");
    EXPECT_EQ(split_top("big.split.1234.sp"), "big.split.sp");
    EXPECT_EQ(split_top("a.b.split.001.sp"), "a.b.split.sp");
    EXPECT_EQ(split_top("netlist.split.001"), "netlist.split");
    EXPECT_EQ(split_top("big.split.sp"), "");
    EXPECT_EQ(split_top("big.sp"), "");
    EXPECT_EQ(split_top("big.split.old.sp"), "");
    EXPECT_EQ(split_top("big.split..sp"), "");
    EXPECT_EQ(split_top(".split.001.sp"), "");
}

TEST(Split, ATextWithinTheLimitHasNoCopy) {
    SplitPlan plan = split_plan("dir/big.sp", "big.sp", "r1 a b 1\n", lines_limit(1));
    EXPECT_TRUE(plan.files.empty());
    EXPECT_EQ(plan.error,
              "dir/big.sp is within the limit (9 bytes, 1 lines): there is nothing to split");
}
