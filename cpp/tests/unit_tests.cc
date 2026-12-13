// Tests of the parts of the parser that are easy to get wrong on their
// own: numbers, the text of a file, `.lib` sections, the pool of threads,
// and the loader of included files.
//
// The syntax of statements is tested by the dumps of whole decks (see
// expected.py and parity.py), not here.
//
// No test framework: CHECK prints the line of a check that fails, and the
// program returns 1 when one did.
#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

#include "deck/lib_file.h"
#include "deck/task_pool.h"
#include "scan/number.h"
#include "spice/parser.h"
#include "text/decode.h"

namespace {

using namespace spice;
namespace fs = std::filesystem;

int failed_checks = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            ++failed_checks;                                                      \
            std::cerr << __FILE__ << ":" << __LINE__ << ": " #condition "\n";      \
        }                                                                         \
    } while (false)

// ---------------------------------------------------------------- numbers

bool near(double a, double b) { return std::fabs(a - b) <= 1e-12 * std::fabs(b); }

// Whether `text` starts with a number of value `value` that is `len` bytes
// long.
bool number_is(std::string_view text, double value, std::size_t len, bool exact) {
    ScannedNumber n;
    return scan_number(text, n) && near(n.value, value) && n.len == len && n.exact == exact;
}

void test_numbers() {
    CHECK(number_is("1.5", 1.5, 3, true));
    CHECK(number_is("-2e-3 x", -2e-3, 5, true));
    CHECK(number_is("10k", 1e4, 3, true));
    CHECK(number_is("1meg", 1e6, 4, true));
    CHECK(number_is("1MEG", 1e6, 4, true));
    CHECK(number_is("3m", 3e-3, 2, true));    // `m` is milli
    CHECK(number_is("10pF", 1e-11, 4, false)); // the `F` is ignored
    CHECK(number_is("20db", 10, 4, true));
    CHECK(number_is("1e-3k", 1e-3, 5, true));  // a scale after an exponent is ignored
    CHECK(number_is(".5", 0.5, 2, true));
    ScannedNumber n;
    CHECK(!scan_number("abc", n));
    CHECK(!scan_number("", n));
    CHECK(!scan_number("-", n));
}

// ------------------------------------------------------ the text of a file

void test_decode() {
    // A byte order mark is removed.
    CHECK(decode_text("\xEF\xBB\xBFr1 a b 1\n").text == "r1 a b 1\n");

    // A lone CR ends a line; CR LF stays one line end.
    DecodedText mac = decode_text("a\rb\r\nc\n");
    CHECK(count_lines(mac.text) == 3);
    CHECK(mac.lone_cr == std::vector<std::uint32_t>{1});

    // A byte that is not UTF-8 is kept as a private character.
    DecodedText latin1 = decode_text("r1 a b 1\nc1 a b 1\xB5\n");
    CHECK(latin1.first_non_utf8 == 2);
    CHECK(find_raw_byte(latin1.text) == 17);
    CHECK(decode_text("r1 a b 1\n").first_non_utf8 == 0);

    // A `\` line is joined with the next one, and line 3 stays line 3.
    std::string joined = decode_text("r1 a b \\\n1k\nr2 a b 2\n").text;
    CHECK(joined.rfind("r1 a b  1k\n", 0) == 0);
    CHECK(count_lines(joined) == 3);
    CHECK(joined.substr(joined.size() - 9) == "r2 a b 2\n");

    // `//` starts a comment, as `$` does.
    CHECK(decode_text("r1 a b 1 // one\n").text == "r1 a b 1 $  one\n");
}

// ---------------------------------------------------------- `.lib` sections

void test_lib_sections() {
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
                             ".endl tt\n"));
    std::string body;
    std::uint32_t lines_before = 0;
    CHECK(lib.section("ff", body, lines_before));
    // (the text starts at the end of the name, on the `.lib` line)
    CHECK(body == "\n.param a=2\n");
    CHECK(lines_before == 5);
    // With two sections of one name, the last one is read.
    CHECK(lib.section("tt", body, lines_before));
    CHECK(body == "\n.param a=3\n");
    CHECK(lines_before == 8);
    CHECK(!lib.section("ss", body, lines_before));

    // A `.lib <name>` line inside a section is passed over.
    std::string outer = ".param a=1\n.lib inner\n.param b=2\n";
    blank_section_lines(outer);
    CHECK(outer.find(".lib") == std::string::npos);
    CHECK(count_lines(outer) == 3);
    CHECK(outer.find(".param b=2") != std::string::npos);
}

// ------------------------------------------------------ the pool of threads

void test_task_pool() {
    for (unsigned threads : {1u, 4u}) {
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
        CHECK(done == 700);
        // The pool can be used again after `wait`.
        pool.run([&done] { ++done; });
        pool.wait();
        CHECK(done == 701);
    }
}

// -------------------------------------------------------------- the loader

// A folder of test files, removed at the end.
class TestFolder {
  public:
    TestFolder() : path_(fs::temp_directory_path() / "spice_unit_tests") {
        fs::remove_all(path_);
        fs::create_directories(path_);
    }
    ~TestFolder() { fs::remove_all(path_); }

    // Writes the file `name` (its folders are made) and gives its path.
    std::string write(const std::string& name, const std::string& text) const {
        fs::path file = path_ / name;
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << text;
        return file.string();
    }
    std::string path(const std::string& name) const { return (path_ / name).string(); }

  private:
    fs::path path_;
};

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

void test_loader_reads_each_file_once() {
    TestFolder folder;
    std::string top = folder.write("top.sp", "title\n"
                                             ".inc 'a.sp'\n"
                                             ".inc 'b.sp'\n"
                                             ".lib 'models.lib' tt\n"
                                             "r1 n1 0 1k\n");
    folder.write("a.sp", ".inc 'shared.sp'\nr2 n1 0 1k\n");
    folder.write("b.sp", ".inc 'shared.sp'\n.inc 'top.sp'\n"); // (a cycle)
    folder.write("shared.sp", "c1 n1 0 1p\n");
    folder.write("models.lib", ".lib tt\n.param corner=1\n.endl\n");

    for (unsigned threads : {1u, 8u}) {
        Deck deck = parse_with(top, threads);
        CHECK(files_of(deck) == (std::vector<std::string>{
                                    folder.path("top.sp"), folder.path("a.sp"),
                                    folder.path("shared.sp"), folder.path("b.sp"),
                                    folder.path("models.lib") + ":tt"}));
        CHECK(deck.includes.size() == 6);
        for (const IncludeResult& include : deck.includes) CHECK(include.ok());

        const Scope& root = deck.files[deck.top_files[0]]->root;
        CHECK(root.resistors.size() == 1);
        CHECK(root.includes.size() == 3);
        CHECK(root.diagnostics.empty());
        // Deck::includes is in the order of the deck: the lines of the
        // top file, then the line of `a.sp`, then the lines of `b.sp`.
        CHECK(root.includes[0].request == 0);
        CHECK(root.includes[2].request == 2);
        CHECK(deck.files[1]->root.includes[0].request == 3);
        // Both lines of `shared.sp` name one file, and the cycle ends at
        // the top file.
        const Scope& b = deck.files[3]->root;
        CHECK(deck.includes[b.includes[0].request].file == 2);
        CHECK(deck.includes[b.includes[1].request].file == 0);
        CHECK(deck.files[4]->root.params.size() == 1);
    }
}

void test_loader_names_a_file_by_its_first_include() {
    TestFolder folder;
    // `x.sp` is reached under three spellings. In the order of the deck,
    // the one in `sub/a.sp` is the first.
    std::string top = folder.write("top.sp", "title\n"
                                             ".inc 'sub/a.sp'\n"
                                             ".inc 'x.sp'\n"
                                             ".inc 'sub/../x.sp'\n");
    folder.write("sub/a.sp", ".inc '../x.sp'\n");
    folder.write("x.sp", ".inc 'y.sp'\n");
    folder.write("y.sp", "r1 a b 1\n");

    for (unsigned threads : {1u, 2u, 8u}) {
        for (int run = 0; run < 20; ++run) {
            Deck deck = parse_with(top, threads);
            CHECK(files_of(deck) ==
                  (std::vector<std::string>{folder.path("top.sp"), folder.path("sub/a.sp"),
                                            folder.path("sub/../x.sp"),
                                            folder.path("sub/../y.sp")}));
        }
    }
}

void test_loader_reports_a_missing_file_on_each_line() {
    TestFolder folder;
    std::string top = folder.write("top.sp", "title\n"
                                             ".inc 'missing.sp'\n"
                                             ".inc 'missing.sp'\n"
                                             ".lib 'models.lib' ss\n"
                                             "r1 a b 1\n");
    folder.write("models.lib", ".lib tt\n.endl\n");

    Deck deck = parse_with(top, 4);
    CHECK(deck.files.size() == 1);
    CHECK(deck.includes.size() == 3);
    CHECK(!deck.includes[0].ok() && deck.includes[0].error.kind == DiagnosticKind::Io);
    CHECK(!deck.includes[1].ok() && deck.includes[1].error.kind == DiagnosticKind::Io);
    CHECK(deck.includes[0].error.pos.line == 2);
    CHECK(deck.includes[1].error.pos.line == 3);
    CHECK(!deck.includes[2].ok() && deck.includes[2].error.kind == DiagnosticKind::NoLibSection);
    // The rest of the file is read.
    CHECK(deck.files[0]->root.resistors.size() == 1);

    // A top file that cannot be read has the error, and the parse returns.
    Deck none = parse_with(folder.path("no_such_file.sp"), 4);
    CHECK(none.files.size() == 1);
    CHECK(none.files[0]->root.diagnostics.size() == 1);
    CHECK(none.files[0]->root.diagnostics[0].kind == DiagnosticKind::Io);
}

void test_loader_looks_in_search_folders() {
    TestFolder folder;
    std::string top = folder.write("top.sp", "title\n"
                                             ".inc 'hidden.sp'\n"
                                             ".option search='deep/er'\n");
    folder.write("deep/er/hidden.sp", "r1 a b 1\n");

    Deck deck = parse_with(top, 4);
    CHECK(files_of(deck) ==
          (std::vector<std::string>{folder.path("top.sp"), folder.path("deep/er/hidden.sp")}));
    CHECK(deck.includes[0].ok());
}

} // namespace

int main() {
    test_numbers();
    test_decode();
    test_lib_sections();
    test_task_pool();
    test_loader_reads_each_file_once();
    test_loader_names_a_file_by_its_first_include();
    test_loader_reports_a_missing_file_on_each_line();
    test_loader_looks_in_search_folders();
    if (failed_checks != 0) {
        std::cerr << failed_checks << " checks failed\n";
        return 1;
    }
    std::cout << "all unit tests passed\n";
    return 0;
}
