// The changes that an editor makes in a text: each one replaces a range, which
// it counts in lines and UTF-16 units.
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "lsp/changes.h"
#include "lsp/columns.h"
#include "lsp_harness.h"
#include "time_limit.h"

using namespace lsp_test;
using spice::lsp::changed_text;

namespace {

// The change of the text from (`line`, `column`) to (`last`, `end`)
std::string change(std::size_t line, std::size_t column, std::size_t last, std::size_t end,
                   const std::string& text) {
    auto place = [](std::size_t at, std::size_t unit) {
        return R"({"line":)" + std::to_string(at) + R"(,"character":)" + std::to_string(unit) + "}";
    };
    return R"({"range":{"start":)" + place(line, column) + R"(,"end":)" + place(last, end) +
           R"(},"text":)" + json_string(text) + "}";
}

std::string list(const std::vector<std::string>& changes) {
    std::string text = "[";
    for (const std::string& one : changes) text += (text.size() > 1 ? "," : "") + one;
    return text + "]";
}

std::string after(const std::string& text, const std::vector<std::string>& changes) {
    Value value;
    EXPECT_TRUE(spice::query::parse_json(list(changes), value));
    return changed_text(text, value.elements());
}

} // namespace

TEST(LspChanges, AChangeReplacesItsRange) {
    const std::string text = "r1 a b 1k\nr2 b c 2k\n.end\n";
    EXPECT_EQ(after(text, {change(1, 7, 1, 9, "47k")}), "r1 a b 1k\nr2 b c 47k\n.end\n");
    EXPECT_EQ(after(text, {change(1, 0, 1, 0, "c1 b 0 1p\n")}),
              "r1 a b 1k\nc1 b 0 1p\nr2 b c 2k\n.end\n");
    EXPECT_EQ(after(text, {change(0, 0, 1, 0, "")}), "r2 b c 2k\n.end\n");
    EXPECT_EQ(after(text, {change(0, 7, 2, 1, "")}), "r1 a b end\n");
    EXPECT_EQ(after(text, {change(3, 0, 3, 0, "* the end")}), text + "* the end");
    // with no range: the whole text
    EXPECT_EQ(after(text, {R"({"text":"* new\n"})"}), "* new\n");
    EXPECT_EQ(after(text, {}), text);
    EXPECT_EQ(after("", {change(0, 0, 0, 0, "r1 a b 1k")}), "r1 a b 1k");
}

TEST(LspChanges, APlaceThatTheTextDoesNotHaveIsTheNearestOne) {
    const std::string text = "r1 a b 1k\r\nr2 b c 2k";
    // (the line break is no part of its line)
    EXPECT_EQ(after(text, {change(0, 7, 0, 99, "9k")}), "r1 a b 9k\r\nr2 b c 2k");
    EXPECT_EQ(after(text, {change(1, 99, 7, 0, "\r\n.end")}), text + "\r\n.end");
    // the end before the start: nothing is taken out
    EXPECT_EQ(after(text, {change(1, 3, 0, 2, "x")}), "r1 a b 1k\r\nr2 xb c 2k");
}

TEST(LspChanges, AColumnCountsUtf16Units) {
    // `µ` is one unit and two bytes, U+1D6FA two units and four bytes
    const std::string text = "* \xC2\xB5 \xF0\x9D\x9B\xBA end\n";
    EXPECT_EQ(after(text, {change(0, 2, 0, 3, "u")}), "* u \xF0\x9D\x9B\xBA end\n");
    EXPECT_EQ(after(text, {change(0, 4, 0, 6, "Ohm")}), "* \xC2\xB5 Ohm end\n");
    EXPECT_EQ(after(text, {change(0, 7, 0, 10, "\xC2\xB5")}),
              "* \xC2\xB5 \xF0\x9D\x9B\xBA \xC2\xB5\n");
}

TEST(LspChanges, EachChangeCountsInTheTextThatTheOnesBeforeItLeft) {
    const std::string text = "aaa\nbbb\nccc\n";
    // from the end to the beginning, as an editor gives those of one step
    EXPECT_EQ(after(text, {change(2, 0, 2, 3, "C"), change(1, 0, 1, 3, "x\ny"),
                           change(0, 1, 0, 1, "-")}),
              "a-aa\nx\ny\nC\n");
    // typed one after the other
    EXPECT_EQ(after(text, {change(1, 3, 1, 3, "1"), change(1, 4, 1, 4, "2"),
                           change(1, 5, 1, 5, "\n"), change(2, 0, 2, 0, "3")}),
              "aaa\nbbb12\n3\nccc\n");
    // at one place: the later one comes before the earlier one
    EXPECT_EQ(after(text, {change(1, 0, 1, 0, "1"), change(1, 0, 1, 0, "2")}),
              "aaa\n21bbb\nccc\n");
    // the whole text, and a change of it
    EXPECT_EQ(after(text, {change(0, 0, 3, 0, ""), R"({"text":"new\n"})", change(0, 3, 0, 3, "er")}),
              "newer\n");
}

// All changes at once give what each one after the other gives.
TEST(LspChanges, AListOfChangesIsTheSameAsOneAfterTheOther) {
    std::mt19937 random(7);
    auto below = [&](std::size_t most) { return random() % (most + 1); };
    const std::vector<std::string> pieces = {"", "x", "\n", "m1 d g\n", "\r\n", "\xC2\xB5",
                                             "\xF0\x9D\x9B\xBA", "\n\n+ w=1u"};
    // a place of `text`: a line, and a column of it
    auto place_in = [&](const std::string& text) {
        std::size_t line = below(static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n')));
        std::size_t start = 0;
        for (std::size_t n = 0; n < line; ++n) start = text.find('\n', start) + 1;
        std::string written = text.substr(start, text.find('\n', start) - start);
        if (!written.empty() && written.back() == '\r') written.pop_back();
        return std::make_pair(line, below(spice::lsp::utf16_column(written, written.size())));
    };
    for (int round = 0; round < 5000; ++round) {
        std::string text;
        for (std::size_t n = below(8); n > 0; --n) text += pieces[below(pieces.size() - 1)];
        std::vector<std::string> changes;
        std::string expected = text;
        for (std::size_t n = below(5); n > 0; --n) {
            auto from = place_in(expected);
            auto to = place_in(expected);
            if (to < from) std::swap(from, to);
            changes.push_back(change(from.first, from.second, to.first, to.second,
                                     pieces[below(pieces.size() - 1)]));
            expected = after(expected, {changes.back()});
        }
        EXPECT_EQ(after(text, changes), expected) << list(changes);
    }
}

// A name that is replaced everywhere in a long netlist: the text is not
// copied for each place.
TEST(LspChanges, ManyChangesOfOneStepTakeOneCopy) {
    const std::size_t lines = 200000;
    std::string text;
    std::string expected;
    std::string changes;
    for (std::size_t n = 0; n < lines; ++n) {
        const std::string name = "m" + std::to_string(n);
        text += name + " out in vss vss nch w=1u l=30n\n";
        expected += name + " out in gnd vss nch w=1u l=30n\n";
    }
    for (std::size_t n = lines; n-- > 0;) {
        const std::size_t at = std::to_string(n).size() + 9;
        changes += (changes.empty() ? "[" : ",") + change(n, at, n, at + 3, "gnd");
    }
    Value value;
    ASSERT_TRUE(spice::query::parse_json(changes + "]", value));
    auto started = std::chrono::steady_clock::now();
    EXPECT_EQ(changed_text(text, value.elements()), expected);
    // (with a copy for each it is 200000 times 6 MB)
    EXPECT_LT(std::chrono::steady_clock::now() - started, time_limit(5s));
}

// The deck is that of the changed text, and so are the folds.
TEST(LspChanges, ADocumentIsReadAsItsChangesLeaveIt) {
    Folder folder;
    std::string top = folder.uri("top.sp");
    auto changed = [&](const std::vector<std::string>& changes) {
        return R"({"textDocument":{"uri":)" + json_string(top) + R"(},"contentChanges":)" +
               list(changes) + "}";
    };
    Batch s;
    auto init = s.request("initialize", "{}");
    s.open(top, kTop);
    // the wrong line `r9 a` gets what it lacks; `x1` calls `local` now, and a
    // line above moves all of it down
    s.notify("textDocument/didChange", changed({change(11, 4, 11, 4, " b 1k")}));
    s.notify("textDocument/didChange",
             changed({change(4, 3, 4, 26, "in out local"), change(1, 0, 1, 0, ".temp 25\n")}));
    auto callee = s.at("textDocument/definition", top, 5, 12);
    auto folds = s.request("textDocument/foldingRange", document(top));
    // a document that is not open has no text to change
    s.notify("textDocument/didChange", change_params(folder.uri("cells.inc"), ".end\n"));
    Answers a = s.run();
    EXPECT_EQ(a.result(init)["capabilities"]["textDocumentSync"]["change"], json_of("2"));
    EXPECT_EQ(a.diagnostics(top), json_of("[]"));
    EXPECT_EQ(place(a.result(callee)), at("top.sp", 8, 8, 13));
    EXPECT_EQ(a.result(folds), json_of(R"([{"startLine": 8, "endLine": 9}])"));
}

#ifndef _WIN32
// One file that is open under two names, by a link: each document has a text
// of its own that its changes are made to. The one that changed last stands
// for the file, and the other one again once that is closed.
TEST(LspChanges, OneFileThatIsOpenUnderTwoNames) {
    Folder folder;
    std::filesystem::path link = folder.path() + "_link";
    std::filesystem::remove(link);
    std::filesystem::create_directory_symlink(folder.path(), link);
    std::string top = folder.uri("top.sp");
    std::string same = spice::lsp::uri_of((link / "top.sp").string());
    auto edit = [](const std::string& uri, const std::string& one) {
        return R"({"textDocument":{"uri":)" + json_string(uri) + R"(},"contentChanges":)" +
               list({one}) + "}";
    };
    // The line of the wrong `r9 a` in each publish for `uri`, in order
    auto wrong_lines = [](const Answers& a, const std::string& uri) {
        std::vector<std::uint64_t> lines;
        for (const Value& message : a.messages()) {
            const Value& params = message["params"];
            const std::string* of = params["uri"].string();
            const std::vector<Value>& marks = params["diagnostics"].elements();
            if (of == nullptr || *of != uri || marks.empty()) continue;
            lines.push_back(*marks[0]["range"]["start"]["line"].natural());
        }
        return lines;
    };
    auto folds = [](int line) {
        return json_of(R"([{"startLine": )" + std::to_string(line) + R"(, "endLine": )" +
                       std::to_string(line + 1) + "}]");
    };
    // three lines more at the beginning of the first, then a line more at the
    // beginning of the second: its wrong line `r9 a` is one line lower
    Live s;
    s.notify("textDocument/didOpen", open_params(top, kTop));
    s.parsed(top);
    s.notify("textDocument/didOpen", open_params(same, kTop));
    s.parsed(same);
    s.notify("textDocument/didChange",
             edit(top, change(1, 0, 1, 0, ".temp 1\n.temp 2\n.temp 3\n")));
    s.parsed(top);
    s.notify("textDocument/didChange", edit(same, change(1, 0, 1, 0, ".temp 4\n")));
    s.parsed(same);
    EXPECT_EQ(s.ask("textDocument/foldingRange", document(top)), folds(10));
    EXPECT_EQ(s.ask("textDocument/foldingRange", document(same)), folds(8));
    // the second is closed: the first has its three lines, and takes changes
    s.notify("textDocument/didClose", document(same));
    s.parsed(top);
    s.notify("textDocument/didChange", edit(top, change(1, 0, 1, 0, ".temp 4\n")));
    s.parsed(top);
    Answers a = s.end();
    std::filesystem::remove(link);
    EXPECT_EQ(wrong_lines(a, same), (std::vector<std::uint64_t>{11, 12}));
    EXPECT_EQ(wrong_lines(a, top), (std::vector<std::uint64_t>{11, 14, 14, 15}));
}

// A link that leads to another file than when its document was opened (the
// newest run of a simulation, say): the document is that file from its next
// change on.
TEST(LspChanges, ALinkThatLeadsToAnotherFile) {
    Folder before;
    Folder after;
    std::filesystem::path link = before.path() + "_latest";
    std::filesystem::remove(link);
    std::filesystem::create_directory_symlink(before.path(), link);
    std::string top = spice::lsp::uri_of((link / "top.sp").string());
    Live s;
    s.notify("textDocument/didOpen", open_params(top, kTop));
    s.parsed(top);
    std::filesystem::remove(link);
    std::filesystem::create_directory_symlink(after.path(), link);
    s.notify("textDocument/didChange",
             R"({"textDocument":{"uri":)" + json_string(top) + R"(},"contentChanges":)" +
                 list({change(1, 0, 1, 0, ".temp 4\n")}) + "}");
    s.parsed(top);
    Answers a = s.end();
    std::filesystem::remove(link);
    EXPECT_EQ(a.diagnostics(top)[0]["range"]["start"]["line"], json_of("12"));
}
#endif
