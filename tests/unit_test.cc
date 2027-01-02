// The parts of the parser that are easy to get wrong on their own: numbers,
// the text of a file, `.lib` sections, the pool of threads, the loader of
// included files, and the texts that a caller supplies. (The syntax of
// statements is tested by the dumps of whole decks, in expected.py.)
#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "deck/lib_file.h"
#include "deck/paths.h"
#include "deck/task_pool.h"
#include "scan/number.h"
#include "spice/parser.h"
#include "temp_folder.h"
#include "text/decode.h"

using namespace spice;

namespace {

namespace fs = std::filesystem;

bool near(double a, double b) { return std::fabs(a - b) <= 1e-12 * std::fabs(b); }

// Whether `text` starts with a number of value `value` that is `len` bytes
// long.
bool number_is(std::string_view text, double value, std::size_t len, bool exact) {
    ScannedNumber n;
    return scan_number(text, n) && near(n.value, value) && n.len == len && n.exact == exact;
}

Deck parse_with(const std::string& top, unsigned threads) {
    ParseOptions options;
    options.threads = threads;
    return parse_deck({top}, options);
}

// The paths of the files of `deck`, in its order, each with its section.
std::vector<std::string> files_of(const Deck& deck) {
    std::vector<std::string> names;
    for (const auto& file : deck.files) {
        names.push_back(file->section.empty() ? file->path : file->path + ":" + file->section);
    }
    return names;
}

// The file of `deck` whose path ends with `name`.
const SourceFile& file_named(const Deck& deck, const char* name) {
    for (const auto& file : deck.files) {
        if (fs::path(file->path).filename() == name) return *file;
    }
    ADD_FAILURE() << "no file " << name << " in the deck";
    return *deck.files[0];
}

} // namespace

TEST(Number, Scan) {
    EXPECT_TRUE(number_is("1.5", 1.5, 3, true));
    EXPECT_TRUE(number_is("-2e-3 x", -2e-3, 5, true));
    EXPECT_TRUE(number_is("10k", 1e4, 3, true));
    EXPECT_TRUE(number_is("1meg", 1e6, 4, true));
    EXPECT_TRUE(number_is("1MEG", 1e6, 4, true));
    EXPECT_TRUE(number_is("3m", 3e-3, 2, true));     // `m` is milli
    EXPECT_TRUE(number_is("10pF", 1e-11, 4, false)); // the `F` is ignored
    EXPECT_TRUE(number_is("4k7", 4e3, 3, false));    // digits after a scale too (`r_digits_after`)
    EXPECT_TRUE(number_is("1_000", 1, 5, false));    // (`param_quoted_underscore`)
    EXPECT_TRUE(number_is("1.2.3", 1.2, 3, true));   // (`param_quoted_points`: an error in quotes)
    EXPECT_TRUE(number_is("20db", 10, 4, true));
    EXPECT_TRUE(number_is("1e-3k", 1e-3, 5, true)); // a scale after an exponent is ignored
    EXPECT_TRUE(number_is(".5", 0.5, 2, true));
    ScannedNumber n;
    EXPECT_FALSE(scan_number("abc", n));
    EXPECT_FALSE(scan_number("", n));
    EXPECT_FALSE(scan_number("-", n));
}

TEST(Decode, ByteOrderMarkIsRemoved) {
    EXPECT_EQ(decode_text("\xEF\xBB\xBFr1 a b 1\n").text, "r1 a b 1\n");
}

TEST(Decode, LoneCrEndsALine) {
    // CR LF stays one line end.
    DecodedText mac = decode_text("a\rb\r\nc\n");
    EXPECT_EQ(count_lines(mac.text), 3u);
    EXPECT_EQ(mac.lone_cr, std::vector<std::uint32_t>{1});
}

TEST(Decode, ByteNotUtf8IsKeptAsAPrivateCharacter) {
    DecodedText latin1 = decode_text("r1 a b 1\nc1 a b 1\xB5\n");
    EXPECT_EQ(latin1.first_non_utf8, 2u);
    EXPECT_EQ(find_raw_byte(latin1.text), 17u);
    EXPECT_EQ(decode_text("r1 a b 1\n").first_non_utf8, 0u);
}

// The joined line keeps the lines after it at their numbers.
TEST(Decode, BackslashJoinsTheNextLine) {
    std::string joined = decode_text("r1 a b \\\n1k\nr2 a b 2\n").text;
    EXPECT_EQ(joined.rfind("r1 a b  1k\n", 0), 0u);
    EXPECT_EQ(count_lines(joined), 3u);
    EXPECT_EQ(joined.substr(joined.size() - 9), "r2 a b 2\n");
}

TEST(Decode, DoubleSlashStartsAComment) {
    EXPECT_EQ(decode_text("r1 a b 1 // one\n").text, "r1 a b 1 $  one\n");
}

// Only HSPICE can read the lines below `.prot freelib`. They become blanks, so all else keeps its
// place, and no character of them joins lines, starts a comment or is a statement.
TEST(Decode, EncryptedLinesBecomeBlanks) {
    const auto blanked = [](std::string text, const std::string& encrypted) {
        const std::size_t at = text.find(encrypted);
        for (std::size_t k = at; k < at + encrypted.size(); ++k) {
            if (text[k] != '\n') text[k] = ' ';
        }
        return text;
    };
    const std::string encrypted = "Q'x{;//\nm1 .op\n.ab 3 \"\n $\\";
    for (const std::string start : {".prot freelib", " .PROTECT  FreeLib", ".prot custom $ 1",
                                    ".protec ddl1", ".prot ddl2"}) {
        // `metaencrypt` encrypts the `.unprot` line too: the next command ends the text then
        for (const std::string next :
             {".unprot", " .UNPROTECT", ".ends nch", ".endl tt", ".subckt a b", ".prot freelib",
              ".MODEL n nmos", ".end", ""}) {
            const std::string text =
                ".subckt nch d g s b\n" + start + "\n" + encrypted + "\n" + next + "\n";
            SCOPED_TRACE(text);
            const DecodedText decoded = decode_text(text);
            EXPECT_EQ(decoded.text, blanked(text, encrypted));
            EXPECT_TRUE(decoded.semicolon.empty());
        }
    }
    EXPECT_EQ(decode_text(".prot freelib\n\xB5\n").first_non_utf8, 0u);
    // Up to the `.unprot` line, whatever comes before it
    std::string text = ".prot freelib\nx1\n.end\n.ends\n.unprot\n.end\n";
    EXPECT_EQ(decode_text(text).text, blanked(text, "x1\n.end\n.ends"));
    // ... unless it is that of another `.prot` line: of a later one, or of the region around
    text = ".prot freelib\nx1\n.ends\n.prot\nr1 a b 1\n.unprot\n";
    EXPECT_EQ(decode_text(text).text, blanked(text, "x1"));
    text = ".prot\n.prot freelib\nx1\n.ends\nr1 a b 1\n.unprot\n";
    EXPECT_EQ(decode_text(text).text, blanked(text, "x1"));
}

// Without such a word the text can be read
TEST(Decode, OtherProtectedLinesStay) {
    for (const std::string text :
         {".prot\nx1\n.unprot\n", ".prot $ freelib\nx1\n", ".protect all\nx1\n.unprot\n",
          "* .prot freelib\nx1\n", ".param prot=1 .prot freelib\nx1\n", ".prot freelibs\nx1\n"}) {
        EXPECT_EQ(decode_text(text).text, text);
    }
}

// HSPICE reads a file that is encrypted with a key, and netlists that are compressed
TEST(Decode, AFileThatIsNoText) {
    std::string bytes;
    for (unsigned k = 0; k < 600; ++k) bytes.push_back(static_cast<char>(k * 167 + k / 256));
    EXPECT_TRUE(decode_text(bytes).is_binary);
    EXPECT_EQ(decode_text(bytes).text, "");
    EXPECT_TRUE(decode_text(std::string("r\0"
                                        "1\0 \0a\0 \0b\0 \0"
                                        "1\0\n\0",
                                        18))
                    .is_binary);
    // Odd characters are no reason to leave a text out
    const std::string text = "\x1Br1 a b 1\x01\n\tc1 a b 1p\r\n\x1A";
    EXPECT_FALSE(decode_text(text).is_binary);
    EXPECT_EQ(decode_text(text).text, text);
}

TEST(LibFile, Sections) {
    LibFile lib(decode_bytes("* corners\n"
                             ".lib tt\n"
                             ".param a=1\n"
                             "\n"
                             ".endl tt\n"
                             ".LIB FF\n"
                             ".param a=2\n"
                             ".endl\n"
                             ".lib tt\n"
                             ".param a=3\n"
                             ".endl tt\n"
                             ".lib sf extra\n"
                             ".param a=4\n"
                             ".endl sf\n"));
    std::string body;
    std::uint32_t lines_before = 0;
    EXPECT_TRUE(lib.section("ff", body, lines_before));
    // the text starts at the end of the name, on the `.lib` line
    EXPECT_EQ(body, "\n.param a=2\n");
    EXPECT_EQ(lines_before, 5u);
    // Of two sections with one name, HSPICE reads the first (decks `lib_two_sections*` of
    // tests/hspice)
    EXPECT_TRUE(lib.section("tt", body, lines_before));
    EXPECT_EQ(body, "\n.param a=1\n");
    EXPECT_EQ(lines_before, 1u);
    EXPECT_FALSE(lib.section("ss", body, lines_before));
    // A line with more words defines none (deck `lib_more_words`)
    EXPECT_FALSE(lib.section("sf", body, lines_before));
    EXPECT_EQ(lib.defined_sections(), (std::vector<std::string>{"tt", "FF"}));
}

// The name of a section is the whole first word of its `.lib` line: `tt` is
// not a part of `tt-lv` or `tt.hv`, wherever they are in the file.
TEST(LibFile, SectionIsFoundByItsWholeName) {
    LibFile lib(decode_bytes(".lib TT $ typical\n"
                             ".param a=1\n"
                             ".endl tt\n"
                             ".lib tt-lv\n"
                             ".param a=2\n"
                             ".endl tt-lv\n"
                             ".lib tt.hv\n"
                             ".param a=3\n"
                             ".endl\n"));
    std::string body;
    std::uint32_t lines_before = 0;
    EXPECT_TRUE(lib.section("tt", body, lines_before));
    // the comment after the name is a part of the first line of the text
    EXPECT_EQ(body, " $ typical\n.param a=1\n");
    EXPECT_EQ(lines_before, 0u);
    EXPECT_TRUE(lib.section("tt-lv", body, lines_before));
    EXPECT_EQ(body, "\n.param a=2\n");
    EXPECT_FALSE(lib.section("t", body, lines_before));
    EXPECT_FALSE(lib.section("tt-", body, lines_before));
    EXPECT_EQ(lib.defined_sections(), (std::vector<std::string>{"TT", "tt-lv", "tt.hv"}));
}

// A comma is a delimiter of HSPICE (docs/HSPICE.md, "Comments, quotes and
// continuation lines"), so it is no part of the name, nor of the text of the section
TEST(LibFile, ACommaEndsTheNameOfASection) {
    LibFile lib(decode_bytes(".lib tt,\n"
                             ".param a=1\n"
                             ".endl\n"));
    std::string body;
    std::uint32_t lines_before = 0;
    EXPECT_TRUE(lib.section("tt", body, lines_before));
    EXPECT_EQ(body, "\n.param a=1\n");
    EXPECT_FALSE(lib.section("tt,", body, lines_before));
    EXPECT_EQ(lib.defined_sections(), (std::vector<std::string>{"tt"}));
}

// The index of the sections keeps the rules of a walk over the lines for
// each name: a `.lib` line inside a section is a part of it, the first
// `.endl` closes it, a section of one name can start inside one of another,
// and a section with no `.endl` is not one.
TEST(LibFile, EachNameIsReadOnItsOwn) {
    LibFile lib(decode_bytes(".lib a\n" // 0
                             "ra\n"
                             ".lib b\n" // 2: inside `a`, and opens `b`
                             "rb\n"
                             ".lib a\n" // 4: a part of `a`
                             ".endl\n"  // 5: closes `a` and `b`
                             ".endl\n"  // 6: closes nothing
                             ".lib a\n" // 7: a second `a`
                             "ra2\n"
                             ".endl\n"
                             ".lib c\n" // 10: no `.endl` after it
                             "rc\n"));
    std::string body;
    std::uint32_t lines_before = 0;
    EXPECT_TRUE(lib.section("a", body, lines_before));
    EXPECT_EQ(body, "\nra\n.lib b\nrb\n.lib a\n");
    EXPECT_EQ(lines_before, 0u);
    EXPECT_TRUE(lib.section("b", body, lines_before));
    EXPECT_EQ(body, "\nrb\n.lib a\n");
    EXPECT_EQ(lines_before, 2u);
    EXPECT_FALSE(lib.section("c", body, lines_before));
    EXPECT_FALSE(lib.section("", body, lines_before));
}

TEST(Loader, LoadsTheSectionOfExactlyItsName) {
    TempFolder folder;
    std::string top = folder.write("top.sp", "* t\n.lib 'm.lib' tt\n").string();
    folder.write("m.lib", ".lib tt\nr_tt a b 1\n.endl tt\n.lib tt-lv\nr_ttlv a b 2\n.endl tt-lv\n");

    Deck deck = parse_with(top, 2);
    ASSERT_EQ(deck.files.size(), 2u);
    const Scope& section = deck.files[1]->root;
    EXPECT_TRUE(section.diagnostics.empty());
    ASSERT_EQ(section.resistors.size(), 1u);
    EXPECT_EQ(text_of(deck.files[1]->text, section.resistors[0].name), "r_tt");
}

TEST(LibFile, LibLineInsideASectionIsPassedOver) {
    std::string outer = ".param a=1\n.lib inner\n.param b=2\n";
    blank_section_lines(outer);
    EXPECT_EQ(outer.find(".lib"), std::string::npos);
    EXPECT_EQ(count_lines(outer), 3u);
    EXPECT_NE(outer.find(".param b=2"), std::string::npos);
}

TEST(TaskPool, TasksStartTasks) {
    for (unsigned threads : {1u, 4u}) {
        SCOPED_TRACE(threads);
        TaskPool pool(threads);
        std::atomic<int> done{0};
        // Each task starts two more, three levels deep: 100 * (1 + 2 + 4).
        std::function<void(int)> task = [&](int depth) {
            ++done;
            if (depth == 2) return;
            pool.run([&task, depth] { task(depth + 1); });
            pool.run([&task, depth] { task(depth + 1); });
        };
        for (int k = 0; k < 100; ++k) pool.run([&task] { task(0); });
        pool.wait();
        EXPECT_EQ(done, 700);
        // The pool can be used again after `wait`.
        pool.run([&done] { ++done; });
        pool.wait();
        EXPECT_EQ(done, 701);
    }
}

TEST(Loader, ReadsEachFileOnce) {
    TempFolder folder;
    std::string top = folder
                          .write("top.sp", "title\n"
                                           ".inc 'a.sp'\n"
                                           ".inc 'b.sp'\n"
                                           ".lib 'models.lib' tt\n"
                                           "r1 n1 0 1k\n")
                          .string();
    folder.write("a.sp", ".inc 'shared.sp'\nr2 n1 0 1k\n");
    folder.write("b.sp", ".inc 'shared.sp'\n.inc 'top.sp'\n"); // a cycle
    folder.write("shared.sp", "c1 n1 0 1p\n");
    folder.write("models.lib", ".lib tt\n.param corner=1\n.endl\n");

    for (unsigned threads : {1u, 8u}) {
        SCOPED_TRACE(threads);
        Deck deck = parse_with(top, threads);
        ASSERT_EQ(files_of(deck),
                  (std::vector<std::string>{folder.file("top.sp"), folder.file("a.sp"),
                                            folder.file("shared.sp"), folder.file("b.sp"),
                                            folder.file("models.lib") + ":tt"}));
        ASSERT_EQ(deck.includes.size(), 6u);
        for (const IncludeResult& include : deck.includes) EXPECT_TRUE(include.ok());

        const Scope& root = deck.files[deck.top_files[0]]->root;
        EXPECT_EQ(root.resistors.size(), 1u);
        ASSERT_EQ(root.includes.size(), 3u);
        EXPECT_TRUE(root.diagnostics.empty());
        // Deck::includes is in the order of the deck: the lines of the
        // top file, then the line of `a.sp`, then the lines of `b.sp`.
        EXPECT_EQ(&deck.included(root.includes[0]), &deck.includes[0]);
        EXPECT_EQ(&deck.included(root.includes[2]), &deck.includes[2]);
        EXPECT_EQ(&deck.included(deck.files[1]->root.includes[0]), &deck.includes[3]);
        // Both lines of `shared.sp` name one file, and the cycle ends at
        // the top file.
        const Scope& b = deck.files[3]->root;
        EXPECT_EQ(deck.included(b.includes[0]).file, 2u);
        EXPECT_EQ(deck.included(b.includes[1]).file, 0u);
        EXPECT_EQ(deck.files[4]->root.params.size(), 1u);
    }
}

// `x.sp` is reached under three spellings; in the order of the deck, the
// one in `sub/a.sp` is the first.
TEST(Loader, NamesAFileByItsFirstInclude) {
    TempFolder folder;
    std::string top = folder
                          .write("top.sp", "title\n"
                                           ".inc 'sub/a.sp'\n"
                                           ".inc 'x.sp'\n"
                                           ".inc 'sub/../x.sp'\n")
                          .string();
    folder.write("sub/a.sp", ".inc '../x.sp'\n");
    folder.write("x.sp", ".inc 'y.sp'\n");
    folder.write("y.sp", "r1 a b 1\n");

    std::vector<std::string> expected{folder.file("top.sp"), folder.file("sub/a.sp"),
                                      folder.file("sub/../x.sp"), folder.file("sub/../y.sp")};
    for (unsigned threads : {1u, 2u, 8u}) {
        SCOPED_TRACE(threads);
        for (int run = 0; run < 20; ++run) {
            EXPECT_EQ(files_of(parse_with(top, threads)), expected);
        }
    }
}

TEST(Loader, ReportsAMissingFileOnEachLine) {
    TempFolder folder;
    std::string top = folder
                          .write("top.sp", "title\n"
                                           ".inc 'missing.sp'\n"
                                           ".inc 'missing.sp'\n"
                                           ".lib 'models.lib' ss\n"
                                           "r1 a b 1\n")
                          .string();
    folder.write("models.lib", ".lib tt\n.endl\n");

    Deck deck = parse_with(top, 4);
    ASSERT_EQ(deck.files.size(), 1u);
    ASSERT_EQ(deck.includes.size(), 3u);
    EXPECT_FALSE(deck.includes[0].ok());
    EXPECT_EQ(deck.includes[0].error.kind, DiagnosticKind::Io);
    EXPECT_FALSE(deck.includes[1].ok());
    EXPECT_EQ(deck.includes[1].error.kind, DiagnosticKind::Io);
    // The error names the place where the file was looked for
    EXPECT_EQ(deck.includes[0].error.message,
              "Cannot read \"" + folder.file("missing.sp") + "\": No such file or directory");
    EXPECT_EQ(deck.includes[0].error.pos.line, 2u);
    EXPECT_EQ(deck.includes[1].error.pos.line, 3u);
    EXPECT_FALSE(deck.includes[2].ok());
    EXPECT_EQ(deck.includes[2].error.kind, DiagnosticKind::NoLibSection);
    // The rest of the file is read.
    EXPECT_EQ(deck.files[0]->root.resistors.size(), 1u);
}

// The name of a section is read by one rule: where a call names it, on its own
// `.lib` line and after its `.endl`.
TEST(Loader, CallsASectionWithADashOrADotInItsName) {
    TempFolder folder;
    folder.write("m.lib", ".lib tt\n.param a=1\n.endl tt\n"
                          ".lib tt-lv\n.param a=2\n.endl tt-lv\n"
                          ".lib tt.hv,\n.param a=3\n.endl tt.hv\n");
    std::string top = folder
                          .write("top.sp", "* t\n"
                                           ".lib 'm.lib' TT.HV $ high\n"
                                           ".lib 'm.lib'tt-lv\n"
                                           ".lib 'm.lib' tt * typical\n"
                                           ".inc 'm.lib'\n")
                          .string();
    Deck deck = parse_with(top, 2);
    std::vector<std::string> values;
    for (const auto& file : deck.files) {
        EXPECT_TRUE(file->root.diagnostics.empty()) << file->root.diagnostics[0].message;
        for (const KeyValue& p : file->root.params) {
            values.emplace_back(text_of(file->text, p.value.text()));
        }
    }
    EXPECT_EQ(values, (std::vector<std::string>{"3", "2", "1"}));
    ASSERT_EQ(deck.includes.size(), 4u);
    for (const auto& include : deck.includes) EXPECT_TRUE(include.ok());
}

// A `.lib` line that is neither a call nor `.lib <section>` is a syntax
// error on its own line; it does not hide the lines up to the next `.endl`.
TEST(Loader, ALibLineThatIsNotACallOrADefinitionFailsAlone) {
    TempFolder folder;
    std::string top = folder
                          .write("top.sp", "* t\n"
                                           ".lib \"m.lib\" \"tt\"\n"
                                           "r1 a b 1\n"
                                           ".lib \"m.lib\"\n"
                                           "r2 a b 1\n"
                                           ".lib ff\n"
                                           "r3 a b 1\n"
                                           ".endl\n"
                                           "r4 a b 1\n"
                                           ".lib\n"
                                           "r5 a b 1\n"
                                           ".endl\n")
                          .string();
    folder.write("m.lib", ".lib tt\n.endl tt\n");

    Deck deck = parse_with(top, 2);
    ASSERT_EQ(deck.files.size(), 1u);
    const SourceFile& file = *deck.files[0];
    std::vector<std::string> names;
    for (const auto& r : file.root.resistors) names.emplace_back(text_of(file.text, r.name));
    // r3 is in the section `ff`. The bare `.lib` starts none (HSPICE rejects
    // it: `ol_lib_bare_endl`), so r5 is read and the last `.endl` is alone.
    EXPECT_EQ(names, (std::vector<std::string>{"r1", "r2", "r4", "r5"}));
    ASSERT_EQ(file.root.diagnostics.size(), 4u);
    EXPECT_EQ(file.root.diagnostics[0].kind, DiagnosticKind::Syntax);
    EXPECT_EQ(file.root.diagnostics[0].pos.line, 2u);
    EXPECT_EQ(file.root.diagnostics[1].kind, DiagnosticKind::Syntax);
    EXPECT_EQ(file.root.diagnostics[1].pos.line, 4u);
    EXPECT_EQ(file.root.diagnostics[2].kind, DiagnosticKind::Syntax);
    EXPECT_EQ(file.root.diagnostics[2].pos.line, 10u);
    EXPECT_EQ(file.root.diagnostics[3].kind, DiagnosticKind::Unknown);
    EXPECT_EQ(file.root.diagnostics[3].pos.line, 12u);
    EXPECT_TRUE(deck.includes.empty());
}

// The body of a `.variation` or `.design_exploration` block is not read: it
// is one command with the text of the block, and one error says so.
TEST(Loader, AVariationBlockIsKeptAsText) {
    TempFolder folder;
    std::string top = folder
                          .write("top.sp", "* t\n"
                                           ".variation\n"
                                           ".global_variation\n"
                                           "parameter a_vth0=n()\n"
                                           "nmos nch vth0=a_vth0\n"
                                           ".end_global_variation\n"
                                           ".END_VARIATION\n"
                                           "r1 a b 1\n"
                                           ".design_exploration\n"
                                           "x a b\n"
                                           ".end_design_exploration\n"
                                           "r2 a b 1\n"
                                           ".variation\n"
                                           "r3 a b 1\n")
                          .string();
    Deck deck = parse_with(top, 1);
    const SourceFile& file = *deck.files[0];
    const Scope& root = file.root;
    std::vector<std::string> names;
    for (const auto& r : root.resistors) names.emplace_back(text_of(file.text, r.name));
    EXPECT_EQ(names, (std::vector<std::string>{"r1", "r2"}));
    EXPECT_TRUE(root.multiports.empty());
    EXPECT_TRUE(root.subckt_calls.empty());
    ASSERT_EQ(root.commands.size(), 3u);
    EXPECT_EQ(text_of(file.text, root.commands[0].name), "variation");
    EXPECT_EQ(text_of(file.text, root.commands[0].raw),
              "\n.global_variation\nparameter a_vth0=n()\nnmos nch vth0=a_vth0\n"
              ".end_global_variation\n.END_VARIATION");
    EXPECT_EQ(text_of(file.text, root.commands[1].name), "design_exploration");
    ASSERT_EQ(root.diagnostics.size(), 3u);
    // A block that is closed drops no statement of the netlist: a warning.
    // One with no closing line takes the rest of the file: an error.
    EXPECT_EQ(root.diagnostics[0].kind, DiagnosticKind::UnreadBlock);
    EXPECT_EQ(root.diagnostics[1].kind, DiagnosticKind::UnreadBlock);
    EXPECT_TRUE(root.diagnostics[0].is_warning());
    EXPECT_EQ(root.diagnostics[2].kind, DiagnosticKind::Unsupported);
    EXPECT_FALSE(root.diagnostics[2].is_warning());
    EXPECT_EQ(root.diagnostics[0].pos.line, 2u);
    EXPECT_EQ(root.diagnostics[0].message,
              "`.variation` block of 6 lines is not read: its statements are skipped");
    EXPECT_EQ(root.diagnostics[1].pos.line, 9u);
    // With no `.end_variation`, the block takes the rest of the file
    EXPECT_EQ(root.diagnostics[2].pos.line, 13u);
    EXPECT_EQ(root.diagnostics[2].message,
              "`.variation` has no `.end_variation`: it is not read, and the rest of the file "
              "is skipped");
}

// The commands of an ngspice `.control` block are no element lines (`run`, `op`,
// `let x=1`). HSPICE has no such block: one error says so.
TEST(Loader, AControlBlockIsKeptAsText) {
    TempFolder folder;
    const std::string top = folder
                                .write("top.sp", "* t\n"
                                                 "r1 a b 1\n"
                                                 ".control\n"
                                                 "run\n"
                                                 "op\n"
                                                 "let x = v(a)*2\n"
                                                 "* note\n"
                                                 "meas tran t1 when v(a)=1\n"
                                                 ".ENDC\n"
                                                 "r2 a b 1\n"
                                                 ".control\n"
                                                 "quit\n")
                                .string();
    const Deck deck = parse_with(top, 1);
    const SourceFile& file = *deck.files[0];
    const Scope& root = file.root;
    ASSERT_EQ(root.order.size(), 4u);
    EXPECT_EQ(root.resistors.size(), 2u);
    ASSERT_EQ(root.commands.size(), 2u);
    EXPECT_EQ(text_of(file.text, root.commands[0].name), "control");
    ASSERT_EQ(root.diagnostics.size(), 2u);
    EXPECT_EQ(root.diagnostics[0].kind, DiagnosticKind::ControlBlock);
    EXPECT_EQ(root.diagnostics[0].severity(), Severity::Error);
    EXPECT_EQ(root.diagnostics[0].pos.line, 3u);
    EXPECT_NE(root.diagnostics[0].message.find("7 lines"), std::string::npos);
    // With no `.endc`, the block takes the rest of the file
    EXPECT_EQ(root.diagnostics[1].kind, DiagnosticKind::Unsupported);
    EXPECT_EQ(root.diagnostics[1].message,
              "`.control` has no `.endc`: it is not read, and the rest of the file is skipped");
}

// HSPICE ignores `.control`, `.endc` and each line with one word, with a warning, and reads the
// other lines between them (decks `control_*` of tests/hspice)
TEST(Loader, AControlBlockThatHspiceIgnores) {
    auto severity = [](const std::string& lines) {
        TempFolder folder;
        const Deck deck = parse_with(folder.write("top.sp", "* t\n" + lines).string(), 1);
        const std::vector<Diagnostic>& found = deck.files[0]->root.diagnostics;
        EXPECT_EQ(found.size(), 1u) << lines;
        return found.empty() ? Severity::SyntaxError : found[0].severity();
    };
    EXPECT_EQ(severity(".control\nrun\n.endc\n"), Severity::Warning);
    EXPECT_EQ(severity(".control\n.endc\n"), Severity::Warning);
    EXPECT_EQ(severity(".CONTROL\n\n* run\n  op $ x\nquit\n.EndC\nr1 a 0 1\n"), Severity::Warning);
    EXPECT_EQ(severity(".control\nrun\nplot v(a)\n.endc\n"), Severity::Error);
    EXPECT_EQ(severity(".control\nr2 a 0 1k\n.endc\n"), Severity::Error);
    EXPECT_EQ(severity(".control\nrun\n+ v(a)\n.endc\n"), Severity::Error);
    EXPECT_EQ(severity(".control\n.tran 1n 5n\n.endc\n"), Severity::Error);
}

TEST(Loader, UnreadableTopFileHasTheError) {
    TempFolder folder;
    Deck none = parse_with(folder.file("no_such_file.sp"), 4);
    ASSERT_EQ(none.files.size(), 1u);
    ASSERT_EQ(none.files[0]->root.diagnostics.size(), 1u);
    EXPECT_EQ(none.files[0]->root.diagnostics[0].kind, DiagnosticKind::Io);
    EXPECT_EQ(none.files[0]->root.diagnostics[0].message,
              "Cannot read \"" + folder.file("no_such_file.sp") + "\": No such file or directory");
}

// A list of path literals in braces is a list of top files
TEST(Loader, TakesTheTopFilesAsALiteralList) {
    using Names = std::vector<std::string>;
    EXPECT_EQ(files_of(parse_deck({"no_a.sp"})), (Names{"no_a.sp"}));
    EXPECT_EQ(files_of(parse_deck({"no_a.sp", "no_b.sp"})), (Names{"no_a.sp", "no_b.sp"}));
    ParseOptions options;
    options.threads = 2;
    Deck three = parse_deck({"no_a.sp", "no_b.sp", "no_c.sp"}, options);
    EXPECT_EQ(files_of(three), (Names{"no_a.sp", "no_b.sp", "no_c.sp"}));
    EXPECT_EQ(three.top_files.size(), 3u);
    EXPECT_EQ(files_of(parse_top_files({{"no_l.lib", "tt"}})), (Names{"no_l.lib:tt"}));
}

TEST(Loader, LooksInSearchFolders) {
    TempFolder folder;
    std::string top = folder
                          .write("top.sp", "title\n"
                                           ".inc 'hidden.sp'\n"
                                           ".option search='deep/er'\n")
                          .string();
    folder.write("deep/er/hidden.sp", "r1 a b 1\n");

    Deck deck = parse_with(top, 4);
    EXPECT_EQ(files_of(deck),
              (std::vector<std::string>{folder.file("top.sp"), folder.file("deep/er/hidden.sp")}));
    ASSERT_FALSE(deck.includes.empty());
    EXPECT_TRUE(deck.includes[0].ok());
}

TEST(SuppliedText, IsParsed) {
    TempFolder folder;
    std::string top = folder
                          .write("top.sp", "* t\n"
                                           ".inc 'a.sp'\n"
                                           ".inc 'b.sp'\n"
                                           ".lib 'l.lib' tt\n"
                                           "R1 a b 1\n")
                          .string();
    folder.write("a.sp", "R2 a b 2\n");
    folder.write("b.sp", "R3 a b 3\n");
    folder.write("l.lib", ".lib tt\nR4 a b 4\n.endl tt\n");

    std::mutex mutex;
    std::vector<std::string> asked;
    ParseOptions options;
    options.supply = [&](const std::string& path, SuppliedText& supplied) {
        std::string name = fs::path(path).filename().string();
        {
            std::lock_guard<std::mutex> lock(mutex);
            asked.push_back(name);
        }
        if (name != "a.sp") return false;
        // another text for `a.sp`, with an error on its line 2
        supplied.text = decode_text("R5 a b 5\nR6 a\n");
        return true;
    };
    Deck deck = parse_deck({top}, options);

    const SourceFile& a = file_named(deck, "a.sp");
    EXPECT_EQ(a.text, "R5 a b 5\nR6 a\n");
    EXPECT_EQ(a.root.resistors.size(), 1u);
    ASSERT_EQ(a.root.diagnostics.size(), 1u);
    EXPECT_EQ(a.root.diagnostics[0].pos.line, 2u);
    // The other files are read from the disk.
    EXPECT_EQ(file_named(deck, "b.sp").text, "R3 a b 3\n");
    // Asked for each file read as a whole, not for the `.lib` section.
    std::sort(asked.begin(), asked.end());
    EXPECT_EQ(asked, (std::vector<std::string>{"a.sp", "b.sp", "top.sp"}));
}

TEST(SuppliedText, ErrorIsTheReadError) {
    TempFolder folder;
    std::string top = folder.write("top.sp", "* t\n.inc 'a.sp'\nR1 a b 1\n").string();
    folder.write("a.sp", "R2 a b 2\n");

    ParseOptions options;
    options.supply = [](const std::string& path, SuppliedText& supplied) {
        if (fs::path(path).filename() != "a.sp") return false;
        supplied.error = "supplied failure";
        return true;
    };
    Deck deck = parse_deck({top}, options);

    ASSERT_EQ(deck.files.size(), 1u);
    ASSERT_EQ(deck.includes.size(), 1u);
    EXPECT_FALSE(deck.includes[0].ok());
    EXPECT_EQ(deck.includes[0].error.kind, DiagnosticKind::Io);
    EXPECT_NE(deck.includes[0].error.message.find("supplied failure"), std::string::npos);
    EXPECT_EQ(deck.files[0]->root.resistors.size(), 1u);
}

// `decode_text` has joined the `\` lines of a supplied text: the parser does
// not join them again.
TEST(SuppliedText, IsJoinedOnce) {
    TempFolder folder;
    std::string top = folder.write("top.sp", "* t\n.inc 'a.sp'\nR1 a b 1\n").string();
    folder.write("a.sp", "R2 a b 2\n");

    ParseOptions options;
    options.supply = [](const std::string& path, SuppliedText& supplied) {
        if (fs::path(path).filename() != "a.sp") return false;
        supplied.text.text = "R5 a b \\\nR6 c d 6\n";
        return true;
    };
    Deck deck = parse_deck({top}, options);
    EXPECT_EQ(file_named(deck, "a.sp").text, "R5 a b \\\nR6 c d 6\n");
}

// A deck as it was: some of its files are gone now, and others are not as they
// were. Each is read where an include names it, also a `.lib` section, a file
// in a folder that is gone, and one that `.option search` finds.
TEST(StandIn, IsReadInPlaceOfAFile) {
    TempFolder folder;
    folder.write("top.sp", "title\nr0 a b 0\n");
    folder.write("here.sp", "r2 a b 2\n");
    folder.write("here.lib", ".lib tt\nr3 a b 3\n.endl\n");
    folder.write("same.sp", "r4 a b 4\n");
    ParseOptions options;
    const auto then = [&](const std::string& name, const std::string& text) {
        const std::string at = "then/" + std::to_string(options.stand_ins.size());
        options.stand_ins.push_back({folder.file(name), folder.write(at, text).string()});
    };
    then("top.sp", "title\n"
                   ".inc 'gone/a.sp'\n"
                   ".inc 'here.sp'\n"
                   ".lib 'here.lib' tt\n"
                   ".lib 'gone.lib' ff\n"
                   ".inc 'same.sp'\n"
                   ".inc 'found.sp'\n"
                   ".inc 'never.sp'\n"
                   ".option search='gone/deep'\n");
    then("gone/a.sp", "r1 a b 10\n.inc 'b.sp'\n");
    then("gone/b.sp", "r1b a b 11\n");
    then("here.sp", "r2 a b 20\nr2b a\n");
    then("here.lib", "* l\n.lib tt\nr3 a b \\\n30\n.endl\n");
    then("gone.lib", ".lib ff\nr5 a b 50\n.endl\n");
    then("gone/deep/found.sp", "r6 a b 60\n");

    const Deck deck = parse_deck({folder.file("top.sp")}, options);
    EXPECT_EQ(files_of(deck), (std::vector<std::string>{
                                  folder.file("top.sp"), folder.file("gone/a.sp"),
                                  folder.file("gone/b.sp"), folder.file("here.sp"),
                                  folder.file("here.lib") + ":tt", folder.file("gone.lib") + ":ff",
                                  folder.file("same.sp"), folder.file("gone/deep/found.sp")}));
    EXPECT_EQ(file_named(deck, "b.sp").text, "r1b a b 11\n");
    EXPECT_EQ(file_named(deck, "same.sp").text, "r4 a b 4\n"); // as the disk has it
    EXPECT_EQ(file_named(deck, "found.sp").root.resistors.size(), 1u);
    // what is wrong in such a text is said of the file, at its line
    const SourceFile& here = file_named(deck, "here.sp");
    ASSERT_EQ(here.root.diagnostics.size(), 1u);
    EXPECT_EQ(here.root.diagnostics[0].pos.line, 2u);
    const SourceFile& lib = file_named(deck, "here.lib");
    EXPECT_EQ(lib.first_line, 2u);
    EXPECT_EQ(lib.root.resistors.size(), 1u);
    EXPECT_NE(lib.text.find("30"), std::string::npos);
    // the one that is nowhere
    std::size_t failed = 0;
    for (const IncludeResult& include : deck.includes) failed += include.ok() ? 0 : 1;
    EXPECT_EQ(failed, 1u);

    // without them the disk is read
    EXPECT_EQ(parse_deck({folder.file("top.sp")}).files.size(), 1u);
}

// It is one file, also where a line names it through a folder that is not there:
// `sub/sub/../a.sp`. (Each round would be a new file, without an end)
TEST(StandIn, IsOneFileHoweverItsPathIsSpelled) {
    TempFolder folder;
    folder.write("top.sp", "title\n.inc 'sub/a.sp'\n");
    folder.write("sub/a.sp", "r1 a b 1\n");
    ParseOptions options;
    options.stand_ins = {
        {folder.file("sub/a.sp"), folder.write("then", "r1 a b 2\n.inc 'sub/../a.sp'\n").string()}};
    EXPECT_EQ(files_of(parse_deck({folder.file("top.sp")}, options)),
              (std::vector<std::string>{folder.file("top.sp"), folder.file("sub/a.sp")}));
}

TEST(FileNames, DoNotDependOnTheSpelling) {
    namespace fs = std::filesystem;
    const TempFolder folder;
    folder.write("sub/a.sp", "");
    fs::create_directory_symlink(folder.file("sub"), folder.file("link"));
    fs::create_symlink("a.sp", folder.file("sub/b.sp"));
    FileNames names;
    const std::string name = names.of(folder.file("sub/a.sp"));
    for (const char* spelled : {"sub/../sub/a.sp", "link/a.sp", "./sub//a.sp"}) {
        EXPECT_EQ(names.of(folder.file(spelled)), name) << spelled;
    }
    // a file that is a link includes the files beside itself: it is another one
    EXPECT_NE(names.of(folder.file("sub/b.sp")), name);
    // in a folder that is not there, also from the working folder
    EXPECT_EQ(names.of(folder.file("none/more/../a.sp")), names.of(folder.file("none/a.sp")));
    EXPECT_EQ(names.of("./none/a.sp"), names.of("none/a.sp"));
    EXPECT_EQ(names.of("./a.sp"), names.of("a.sp"));
}

// HSPICE reads line 1 of the top file as the title in all cases (decks
// `title_line`, `title_dot`). A library that is loaded directly has no title.
TEST(TitleLine, IsNotParsedUnlessItStartsALibrary) {
    TempFolder folder;
    auto statements = [&](const std::string& line_1) {
        Deck deck = parse_deck({folder.write("top.sp", line_1 + "\n.end\n").string()});
        const Scope& root = deck.files[0]->root;
        return root.options.size() + root.params.size() + root.resistors.size() +
               root.subckts.size() + root.models.size();
    };
    EXPECT_EQ(statements("R1 1 0 1"), 0u);
    EXPECT_EQ(statements(".option parhier=local"), 0u);
    EXPECT_EQ(statements(".param a=1"), 0u);
    EXPECT_EQ(statements(".subckt s a\n.ends"), 1u);
    EXPECT_EQ(statements(".model m nmos"), 1u);
}

// Each is at the first line that it is about, also in a `.lib` section
TEST(Loader, ANoteAboutTheTextIsAtItsLine) {
    TempFolder folder;
    folder.write("lib.sp", ".lib tt\nr8 a b 8\n* \xE9\n.endl\n");
    const std::string top =
        folder.write("top.sp", "title\nr1 a b 1\n* \xE9\nr2 a b 1\rr3 a b 1\n.lib 'lib.sp' tt\n")
            .string();
    const Deck deck = parse_with(top, 1);
    ASSERT_EQ(deck.files.size(), 2u);
    const std::vector<Diagnostic>& notes = deck.files[0]->root.diagnostics;
    ASSERT_EQ(notes.size(), 2u);
    EXPECT_EQ(notes[0].kind, DiagnosticKind::Encoding);
    EXPECT_EQ(notes[0].pos.line, 3u);
    EXPECT_EQ(notes[1].kind, DiagnosticKind::LoneCr);
    EXPECT_EQ(notes[1].pos.line, 4u);
    EXPECT_EQ(deck.files[0]->text.substr(notes[1].pos.start, 2), "r2");
    const std::vector<Diagnostic>& inside = deck.files[1]->root.diagnostics;
    ASSERT_EQ(inside.size(), 1u);
    EXPECT_EQ(inside[0].pos.line, 3u);
}

// A word that starts with `;` starts a comment in ngspice and PSpice
TEST(Decode, ASemicolonStartsAComment) {
    const DecodedText decoded = decode_text("* a ; b\n"
                                            "r1 a b 1 ; one\n"
                                            "; two\n"
                                            "x1 a;b c u ;3\n"
                                            "r2 a b 'x ; y' $ ; four\n"
                                            "r3 a b 1 // ; five\n");
    EXPECT_EQ(decoded.text, "* a ; b\n"
                            "r1 a b 1 $ one\n"
                            "$ two\n"
                            "x1 a;b c u $3\n"
                            "r2 a b 'x ; y' $ ; four\n"
                            "r3 a b 1 $  ; five\n");
    EXPECT_EQ(decoded.semicolon, (std::vector<std::uint32_t>{2, 3, 4}));
}

// HSPICE has no `;` comment (decks `pf_semicolon`, `pf2_semicolon_tail` of
// `tests/hspice`): the lines are read without it, and one error
// of the file says so. HSPICE does not read the title line, nor the lines after
// `.end`.
TEST(Loader, SemicolonCommentsAreOneErrorOfTheFile) {
    TempFolder folder;
    folder.write("lib.sp", ".lib tt\nr8 a b 8 ; in the section\n.endl\n"
                           ".lib ff\nr9 a b 9 ; in another one\n.endl\n");
    const std::string top = folder
                                .write("top.sp", "title ; 1\n"
                                                 "r1 a b 1\n"
                                                 "m1 d g s b n w=1 ; width\n"
                                                 "+ l=2\n"
                                                 "; a line\n"
                                                 "x1 a b inv ; two words\n"
                                                 ".lib 'lib.sp' tt\n"
                                                 ".end\n"
                                                 "r7 a b 1 ; not read\n")
                                .string();
    const Deck deck = parse_with(top, 1);
    ASSERT_EQ(deck.files.size(), 2u);
    const Scope& root = deck.files[0]->root;
    ASSERT_EQ(root.mosfets.size(), 1u);
    EXPECT_EQ(root.mosfets[0].params.size(), 2u);
    ASSERT_EQ(root.subckt_calls.size(), 1u);
    EXPECT_EQ(root.subckt_calls[0].nodes.size(), 2u);
    ASSERT_EQ(root.diagnostics.size(), 1u);
    const Diagnostic& d = root.diagnostics[0];
    EXPECT_EQ(d.kind, DiagnosticKind::Semicolon);
    EXPECT_EQ(d.severity(), Severity::Error);
    EXPECT_EQ(d.pos.line, 3u);
    EXPECT_EQ(deck.files[0]->text.substr(d.pos.start, 2), "m1");

    const Scope& section = deck.files[1]->root;
    EXPECT_EQ(section.resistors.size(), 1u);
    ASSERT_EQ(section.diagnostics.size(), 1u);
    EXPECT_EQ(section.diagnostics[0].pos.line, 2u);

    const std::string clean = folder.write("clean.sp", "title ; 1\nr1 a b 1\n.end\n; x\n").string();
    EXPECT_TRUE(parse_with(clean, 1).files[0]->root.diagnostics.empty());
}

// Also for a run of whole lines of the file.
TEST(DecodeText, ReadsAsTheParser) {
    const std::string bytes = "\xEF\xBB\xBF* t\r\nR1 a b 1 // c\rR2 a\\\n b 2\nR\xE9"
                              "3 a\fb 3\n";
    TempFolder folder;
    std::string top = folder.write("top.sp", bytes).string();
    ParseOptions options;
    options.title_line = TitleLine::Auto;
    Deck deck = parse_deck({top}, options);

    DecodedText decoded = decode_text(bytes);
    ASSERT_FALSE(deck.files.empty());
    EXPECT_EQ(deck.files[0]->text, decoded.text);
    EXPECT_EQ(decoded.first_non_utf8, 5u);
    EXPECT_EQ(decoded.lone_cr, std::vector<std::uint32_t>{2});
    // Lines 3 and 4 (cut after the line break that ends line 4) read as
    // those lines of the whole text.
    std::string part = decode_text("R2 a\\\n b 2\n").text;
    EXPECT_NE(decoded.text.find("\n" + part), std::string::npos);
}
