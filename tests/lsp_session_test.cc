// Sessions of the language server: the documents of an editor, their texts,
// their decks with their diagnostics, outlines and folds, and the places of
// their names.
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

#include "lsp_harness.h"
#include "time_limit.h"

using namespace lsp_test;

namespace {

// The characters `from` to `to` of `line`, counted in UTF-16 units
std::string utf16_slice(const std::string& line, std::uint64_t from, std::uint64_t to) {
    std::string slice;
    std::uint64_t units = 0;
    for (std::size_t k = 0; k < line.size();) {
        unsigned char lead = static_cast<unsigned char>(line[k]);
        std::size_t length = lead < 0x80 ? 1 : lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
        if (units >= from && units < to) slice.append(line, k, length);
        units += length == 4 ? 2 : 1;
        k += length;
    }
    return slice;
}

std::vector<std::string> names_of(const Value& symbols) {
    std::vector<std::string> names;
    for (const Value& symbol : symbols.elements()) names.push_back(string_of(symbol["name"]));
    return names;
}

} // namespace

TEST(LspSession, ANameLeadsToItsDefinition) {
    Folder folder;
    std::string top = folder.uri("top.sp");
    Batch s;
    s.open(top, kTop);
    auto callee = s.at("textDocument/definition", top, 4, 17);
    auto pin = s.at("textDocument/definition", top, 4, 3);
    auto model = s.at("textDocument/definition", top, 6, 15);
    auto param = s.at("textDocument/definition", top, 5, 11);
    auto nested = s.at("textDocument/definition", top, 10, 12);
    auto include = s.at("textDocument/definition", top, 1, 3);
    auto section = s.at("textDocument/declaration", top, 2, 8);
    auto comment = s.at("textDocument/definition", top, 0, 3);
    auto node = s.at("textDocument/definition", top, 5, 4);
    Answers a = s.run();
    EXPECT_EQ(place(a.result(callee)), at("cells.inc", 0, 8, 11));
    // `in` is the first node of `x1`: the port `a` of `inv`
    EXPECT_EQ(place(a.result(pin)), at("cells.inc", 0, 12, 13));
    EXPECT_EQ(place(a.result(model)), at("models.lib", 1, 7, 10));
    EXPECT_EQ(place(a.result(param)), at("top.sp", 3, 17, 21));
    EXPECT_EQ(place(a.result(nested)), at("top.sp", 7, 8, 13));
    EXPECT_EQ(place(a.result(include)), at("cells.inc", 0, 0, 0));
    EXPECT_EQ(std::get<0>(place(a.result(section))), "models.lib");
    EXPECT_TRUE(a.result(comment).is_null());
    // a node of the top level is no definition
    EXPECT_TRUE(a.result(node).is_null());
}

TEST(LspSession, ADocumentHasDiagnosticsAnOutlineAndFolds) {
    Folder folder;
    std::string top = folder.uri("top.sp");
    Batch s;
    auto init = s.request("initialize", "{}");
    s.open(top, kTop);
    auto symbols = s.request("textDocument/documentSymbol", document(top));
    auto folds = s.request("textDocument/foldingRange", document(top));
    auto unknown = s.request("textDocument/unknown", "{}");
    Answers a = s.run();
    EXPECT_EQ(a.result(init)["capabilities"]["definitionProvider"], json_of("true"));
    const std::vector<Value>& diagnostics = a.diagnostics(top).elements();
    ASSERT_EQ(diagnostics.size(), 1u) << text_of(a.diagnostics(top));
    EXPECT_EQ(diagnostics[0]["range"]["start"]["line"], json_of("11"));
    EXPECT_EQ(diagnostics[0]["severity"], json_of("1"));
    const Value& outline = a.result(symbols);
    EXPECT_EQ(names_of(outline),
              (std::vector<std::string>{"local", "vdd_v", "half", "x1", "r1", "m1", "x2"}));
    EXPECT_EQ(outline[0]["children"][0]["name"], json_of(R"("r1")"));
    EXPECT_EQ(outline[0]["range"]["start"]["line"], json_of("7"));
    // (the text of a subckt ends where the line after its `.ends` starts)
    EXPECT_EQ(outline[0]["range"]["end"], json_of(R"({"line": 10, "character": 0})"));
    EXPECT_EQ(outline[3]["detail"], json_of(R"("inv")"));
    EXPECT_EQ(a.result(folds), json_of(R"([{"startLine": 7, "endLine": 8}])"));
    EXPECT_TRUE(std::any_of(a.messages().begin(), a.messages().end(), [&](const Value& m) {
        return m["id"].natural() == unknown && m["error"]["code"] == json_of("-32601");
    }));
}

TEST(LspSession, TheUsesOfADefinitionAreFound) {
    Folder folder;
    std::string top = folder.uri("top.sp");
    Batch s;
    s.open(top, kTop);
    auto subckt = s.at("textDocument/references", top, 4, 17);
    auto param = s.at("textDocument/references", top, 3, 8);
    auto hover = s.at("textDocument/hover", top, 4, 17);
    auto pin = s.at("textDocument/hover", top, 4, 8);
    Answers a = s.run();
    EXPECT_EQ(places(a.result(subckt)),
              (std::vector<Place>{at("cells.inc", 0, 8, 11), at("top.sp", 4, 16, 19)}));
    // `vdd_v` is defined on line 4 and read by `half` on the same line
    EXPECT_EQ(places(a.result(param)),
              (std::vector<Place>{at("top.sp", 3, 7, 12), at("top.sp", 3, 23, 28)}));
    std::string text = string_of(a.result(hover)["contents"]["value"]);
    EXPECT_NE(text.find(".subckt inv a y vdd vss wn=1u"), std::string::npos) << text;
    text = string_of(a.result(pin)["contents"]["value"]);
    EXPECT_EQ(text.rfind("pin 2 of `inv`: port `y`", 0), 0u) << text;
}

TEST(LspSession, AFileOpenedForItselfFindsTheNamesOfTheDeckThatReadsIt) {
    Folder folder;
    std::string top = folder.uri("top.sp");
    std::string cells = folder.uri("cells.inc");
    std::string models = folder.uri("models.lib");
    Batch s;
    s.open(top, kTop);
    s.open(cells, kCells);
    s.open(models, kModels);
    // `nch` of `mn`: no file that `cells.inc` reads defines it
    auto model = s.at("textDocument/definition", cells, 1, 16);
    auto port = s.at("textDocument/definition", cells, 1, 5);
    auto fallback = s.at("textDocument/definition", cells, 2, 22);
    auto uses = s.at("textDocument/references", cells, 0, 9);
    auto symbols = s.request("textDocument/documentSymbol", document(models));
    auto folds = s.request("textDocument/foldingRange", document(models));
    Answers a = s.run();
    EXPECT_EQ(std::get<0>(place(a.result(model))), "models.lib");
    EXPECT_EQ(place(a.result(port)), at("cells.inc", 0, 12, 13));
    EXPECT_EQ(place(a.result(fallback)), at("cells.inc", 0, 24, 26));
    // the uses of a subckt of `cells.inc` are in the deck that reads it
    EXPECT_EQ(places(a.result(uses)),
              (std::vector<Place>{at("cells.inc", 0, 8, 11), at("top.sp", 4, 16, 19)}));
    // the sections of a library file are in its outline
    const Value& outline = a.result(symbols);
    EXPECT_EQ(names_of(outline), (std::vector<std::string>{"lib tt", "lib ff"}));
    EXPECT_EQ(outline[0]["children"][1]["name"], json_of(R"("pch")"));
    EXPECT_EQ(outline[0]["children"][1]["range"]["start"]["line"], json_of("2"));
    EXPECT_EQ(a.result(folds),
              json_of(R"([{"startLine": 0, "endLine": 2}, {"startLine": 4, "endLine": 5}])"));
    EXPECT_EQ(a.diagnostics(cells), json_of("[]"));
}

TEST(LspSession, TheTextInTheEditorIsReadNotTheFile) {
    Folder folder;
    std::string top = folder.uri("top.sp");
    std::string cells = folder.uri("cells.inc");
    Batch s;
    s.open(top, kTop);
    // the editor holds `cells.inc` with one line more at its start
    s.open(cells, std::string("* a new first line\n") + kCells);
    s.change(top, replaced(kTop, "r9 a\n", ""));
    auto callee = s.at("textDocument/definition", top, 4, 17);
    Answers a = s.run();
    EXPECT_EQ(place(a.result(callee)), at("cells.inc", 1, 8, 11));
    EXPECT_EQ(a.diagnostics(top), json_of("[]"));
}

// The decks open, and every third column of each of their lines answers the
// four requests about a position, with no failure of the server. (Every fifth
// deck: all of them take half a minute.)
TEST(LspSession, TheDecksAnswerAtEveryPlace) {
    // (each request waits as long as in the editor: the answers are counted,
    // whatever deck they are of)
    Batch s(spice::lsp::Session::kPatience);
    std::size_t asked = 0;
    const std::vector<std::string> decks = all_decks();
    EXPECT_GT(decks.size(), 1500u);
    for (std::size_t k = 0; k < decks.size(); k += 5) {
        std::string deck = spice::real_path(decks[k]);
        std::string text = utf8_lossy(read_file(deck));
        std::string uri = spice::lsp::uri_of(deck);
        s.open(uri, text);
        std::vector<std::string> lines = lines_of(text);
        for (std::uint32_t line = 0; line < lines.size(); ++line) {
            for (std::uint32_t character = 0; character < lines[line].size() + 1; character += 3) {
                for (const char* method : {"definition", "references", "hover", "declaration"}) {
                    s.at(std::string("textDocument/") + method, uri, line, character);
                    ++asked;
                }
            }
        }
        s.request("textDocument/documentSymbol", document(uri));
        s.request("textDocument/foldingRange", document(uri));
        asked += 2;
    }
    Answers a = s.run();
    std::size_t answered = 0;
    for (const Value& message : a.messages()) {
        EXPECT_FALSE(message.has("error")) << text_of(message);
        if (message.has("id")) ++answered;
    }
    EXPECT_EQ(answered, asked);
}

// A diagnostic marks the word that it is about, not the whole statement.
TEST(LspSession, ADiagnosticMarksTheWrongWord) {
    const std::string deck = "* marks\n"
                             "q1 c b e 2n2222 area=2\n"
                             ".param p=1\n"
                             "+ q={p+1}\n"
                             "m1 d g\n"
                             ".foo bar\n"
                             ".param lone\n"
                             "x1 a b nosuch \xC2\xB5 ; tail\n"
                             ".end\n";
    Folder folder;
    folder.write("marks.sp", deck);
    std::string uri = folder.uri("marks.sp");
    Batch s;
    s.open(uri, deck);
    Answers a = s.run();
    std::vector<std::string> lines = lines_of(deck);
    // the text of a range on one line, counted in UTF-16 units
    std::vector<std::pair<std::uint64_t, std::string>> found;
    std::vector<std::uint64_t> severities;
    for (const Value& d : a.diagnostics(uri).elements()) {
        const Value& start = d["range"]["start"];
        const Value& end = d["range"]["end"];
        EXPECT_EQ(start["line"], end["line"]) << text_of(d);
        std::uint64_t line = natural_of(start["line"]);
        found.emplace_back(line, utf16_slice(lines[line], natural_of(start["character"]),
                                             natural_of(end["character"])));
        severities.push_back(natural_of(d["severity"]));
    }
    EXPECT_EQ(found, (std::vector<std::pair<std::uint64_t, std::string>>{
                         {1, "2n2222"},
                         {3, "{p+1}"},
                         // too few nodes: nothing is wrong but the count
                         {4, "m1 d g"},
                         {5, ".foo"},
                         {6, "lone"},
                         {7, ";"},
                     }));
    EXPECT_EQ(severities, (std::vector<std::uint64_t>{1, 1, 1, 2, 2, 1}));
}

// A statement that a `\` at the end of a line continues: the places on its
// later lines are those of the editor, in both directions.
TEST(LspSession, ABackslashContinuedLineKeepsItsPlaces) {
    const std::string deck = "* joined lines\n"
                             ".param half='1.8/2'\n"
                             ".subckt inv a y\n"
                             "r1 a y \\\n"
                             "  'half*1k'\n"
                             ".ends\n"
                             "x1 in out \\\n"
                             "  inv\n"
                             "q9 c b e \\\n"
                             " 2n2222\n"
                             "r2 in 0 'half*2k'\n"
                             ".end\n";
    Folder folder;
    folder.write("joined.sp", deck);
    std::string uri = folder.uri("joined.sp");
    Batch s;
    s.open(uri, deck);
    // `inv` and `half` on the lines after the `\`
    auto callee = s.at("textDocument/definition", uri, 7, 3);
    auto param = s.at("textDocument/definition", uri, 4, 5);
    auto hover = s.at("textDocument/hover", uri, 4, 5);
    auto after = s.at("textDocument/definition", uri, 10, 10);
    auto hints = s.request("textDocument/inlayHint", all_lines(uri));
    Answers a = s.run();
    EXPECT_EQ(place(a.result(callee)), at("joined.sp", 2, 8, 11));
    EXPECT_EQ(place(a.result(param)), at("joined.sp", 1, 7, 11));
    EXPECT_NE(values_of(a, hover).find("in `x1`: 900m"), std::string::npos) << values_of(a, hover);
    // the lines after the statement are not moved
    EXPECT_EQ(place(a.result(after)), at("joined.sp", 1, 7, 11));
    // the value of `r1` is shown after it on its own line, and the wrong word
    // of `q9` is marked where it stands
    EXPECT_EQ(hints_of(a.result(hints)),
              (Hints{{1, 19, "= 900m"}, {4, 11, "= 900"}, {10, 17, "= 1.8k"}}));
    const std::vector<Value>& marks = a.diagnostics(uri).elements();
    ASSERT_EQ(marks.size(), 1u);
    EXPECT_EQ(marks[0]["range"], json_of(R"({"start": {"line": 9, "character": 1},
                                         "end": {"line": 9, "character": 7}})"));
}

#ifndef _WIN32
// A folder that the editor reaches through a link: the answers name the files
// as the editor does (the diagnostics of the document, the file of a
// definition), not by the path that the link leads to.
TEST(LspSession, TheAnswersNameTheFilesAsTheEditorDoes) {
    Folder folder;
    std::filesystem::path link = folder.path() + "_link";
    std::filesystem::remove(link);
    std::filesystem::create_directory_symlink(folder.path(), link);
    std::string top = spice::lsp::uri_of((link / "top.sp").string());
    std::string cells = spice::lsp::uri_of((link / "cells.inc").string());
    Batch s;
    s.open(top, kTop);
    auto callee = s.at("textDocument/definition", top, 4, 17);
    // an include written with `..` in its path
    std::string link_name = link.filename().string();
    s.change(top, replaced(kTop, "'cells.inc'", "'../" + link_name + "/./cells.inc'"));
    auto through_dots = s.at("textDocument/definition", top, 4, 17);
    // once the included file is open, it has the name of its document
    s.open(cells, kCells);
    auto uses = s.at("textDocument/references", cells, 0, 9);
    Answers a = s.run();
    std::filesystem::remove(link);
    EXPECT_EQ(a.result(callee)["uri"], json_of(json_string(cells)));
    EXPECT_EQ(a.diagnostics(top).elements().size(), 1u);
    // (the `.` and `..` parts of the path are removed)
    EXPECT_EQ(a.result(through_dots)["uri"], json_of(json_string(cells)));
    std::vector<Value> uris;
    for (const Value& location : a.result(uses).elements()) uris.push_back(location["uri"]);
    EXPECT_EQ(uris, (std::vector<Value>{json_of(json_string(cells)), json_of(json_string(top))}));
    // nothing is said about the path that the link leads to
    std::string real = spice::lsp::uri_of(folder.path()) + "/";
    for (const std::string& message : a.texts()) {
        EXPECT_EQ(message.find(real), std::string::npos) << real;
    }
}
#endif

// What the parser could not read in an included file is shown while only the
// deck that includes it is open, and taken back when the file is mended or
// the deck is closed.
TEST(LspSession, TheFaultsOfAnIncludedFileAreShown) {
    Folder folder;
    std::string top = folder.uri("top.sp");
    std::string cells = folder.uri("cells.inc");
    std::string bad = std::string(kCells) + "q9 c b e 2n2222 area=2\n";
    folder.write("cells.inc", bad);
    // only the deck is open: the fault of `cells.inc` is published for it
    {
        Batch s;
        s.open(top, kTop);
        Answers a = s.run();
        EXPECT_EQ(a.published(cells), (std::vector<std::size_t>{1}));
        const Value& fault = a.diagnostics(cells)[0];
        EXPECT_EQ(fault["range"]["start"], json_of(R"({"line": 4, "character": 9})"));
        EXPECT_NE(string_of(fault["message"]).find("`2n2222`"), std::string::npos)
            << text_of(fault);
    }
    // the file is opened and mended in the editor, then the deck is closed
    Live s;
    s.notify("textDocument/didOpen", open_params(top, kTop));
    s.parsed(top);
    s.notify("textDocument/didOpen", open_params(cells, bad));
    s.parsed(cells);
    s.parsed(top);
    s.notify("textDocument/didChange", change_params(cells, kCells));
    s.parsed(cells);
    s.parsed(top);
    s.notify("textDocument/didClose", document(cells));
    s.parsed(top);
    s.notify("textDocument/didClose", document(top));
    Answers a = s.end();
    std::vector<std::size_t> counts = a.published(cells);
    // by the deck; by its own document, with the fault and without; then again
    // by the deck, which reads the file on the disk once the document is
    // closed; and taken back with the deck
    ASSERT_GE(counts.size(), 2u);
    EXPECT_EQ(counts.front(), 1u);
    EXPECT_NE(std::find(counts.begin(), counts.end(), 0u), counts.end());
    EXPECT_EQ(std::vector<std::size_t>(counts.end() - 2, counts.end()),
              (std::vector<std::size_t>{1, 0}));
}

// The faults of an included file stay when one of two decks that include it is
// closed, and they are published once.
TEST(LspSession, TheFaultsOfAFileThatTwoDecksInclude) {
    // Two faults in a deck, and one in a document of its own, where line 1 is
    // the title
    const std::string text = "r1 a\nr2 a\n";
    for (const bool waits : {false, true}) {
        Folder folder;
        std::string bad = folder.uri("bad.inc");
        folder.write("bad.inc", text);
        Live s;
        for (const char* name : {"a.sp", "b.sp"}) {
            const std::string uri = folder.uri(name);
            s.notify("textDocument/didOpen", open_params(uri, "* t\n.include 'bad.inc'\n"));
            s.parsed(uri);
        }
        s.notify("textDocument/didClose", document(folder.uri("b.sp")));
        // The included file is opened and closed: the editor drops what it
        // shows for it, so it is published again. Its own document has a fault
        // to show only when its parse ends before the close.
        s.notify("textDocument/didOpen", open_params(bad, text));
        if (waits) s.parsed(bad);
        s.notify("textDocument/didClose", document(bad));
        s.parsed(folder.uri("a.sp"));
        std::vector<std::size_t> counts = s.end().published(bad);
        const auto own = std::remove(counts.begin(), counts.end(), 1u);
        if (waits) {
            EXPECT_EQ(counts.end() - own, 1);
        }
        counts.erase(own, counts.end());
        EXPECT_EQ(counts, (std::vector<std::size_t>{2, 0, 2}));
    }
}

namespace {

// A deck of `cells` subckts, and a call of one of them in its last line but
// one: large enough that its parse takes a time that an editor notices.
std::string large_deck(std::size_t cells) {
    std::string text = "* a large deck\n";
    for (std::size_t n = 0; n < cells; ++n) {
        text += ".subckt cell" + std::to_string(n) + " a b\nr1 a b 1k\nr2 a b 2k\n.ends\n";
    }
    text += "x1 a b cell7\n.end\n";
    return text;
}

} // namespace

TEST(LspSession, AnAnswerIsOfTheTextAsItIsNow) {
    Folder folder;
    std::string top = folder.uri("top.sp");
    const std::uint32_t cells = 150000;
    std::string text = large_deck(cells);
    // the line of `x1`, and the line of `.subckt cell7`
    std::uint32_t call = 1 + 4 * cells;
    std::uint32_t header = 1 + 4 * 7;
    Batch s;
    s.open(top, text);
    auto before = s.at("textDocument/definition", top, call, 9);
    // three lines more at the top, not saved
    s.change(top, "* one\n* two\n* three\n" + text);
    auto after = s.at("textDocument/definition", top, call + 3, 9);
    Answers a = s.run();
    EXPECT_EQ(std::get<1>(place(a.result(after))), header + 3);
    // (the request before the change is answered too, with the deck of the
    // text that the editor has now)
    EXPECT_TRUE(std::any_of(a.messages().begin(), a.messages().end(),
                            [&](const Value& m) { return m["id"].natural() == before; }));
}

// An entry of the outline covers its statement with the `+` lines (the editor
// shows the entry of the line of the cursor), and a line starts one fold only.
TEST(LspSession, AStatementOfSeveralLinesIsOneEntryAndOneFold) {
    Folder folder;
    std::string top = folder.uri("top.sp");
    const std::string text = "* outline\n"
                             ".model nch nmos\n"
                             "+ level=1\n"
                             "* note\n"
                             "+ tox=1n\n"
                             "x1 a b\n"
                             "+ inv\n"
                             ".subckt inv a b\n"
                             "r1 a b 1k\n"
                             ".ends\n"
                             ".data d a\n"
                             "+ 1\n"
                             "+ 2\n"
                             ".enddata\n"
                             ".end\n";
    Batch s;
    s.open(top, text);
    auto symbols = s.request("textDocument/documentSymbol", document(top));
    auto folds = s.request("textDocument/foldingRange", document(top));
    Answers a = s.run();
    std::vector<std::tuple<std::string, std::uint64_t, std::uint64_t>> lines;
    for (const Value& symbol : a.result(symbols).elements()) {
        lines.emplace_back(string_of(symbol["name"]), natural_of(symbol["range"]["start"]["line"]),
                           natural_of(symbol["range"]["end"]["line"]));
    }
    EXPECT_EQ(lines, (std::vector<std::tuple<std::string, std::uint64_t, std::uint64_t>>{
                         {"inv", 7, 10}, {"nch", 1, 4}, {"x1", 5, 6}}));
    std::vector<std::pair<std::uint64_t, std::uint64_t>> found;
    for (const Value& fold : a.result(folds).elements()) {
        found.emplace_back(natural_of(fold["startLine"]), natural_of(fold["endLine"]));
    }
    std::sort(found.begin(), found.end());
    EXPECT_EQ(found, (std::vector<std::pair<std::uint64_t, std::uint64_t>>{
                         {1, 4}, {5, 6}, {7, 8}, {10, 12}}));
}

// An editor shows a limited number of folds, and of more it keeps the first
// ones. The server gives no more than the limit: the blocks of the whole text
// before the statements.
TEST(LspSession, TheFoldsAreChosenForTheLimitOfTheEditor) {
    Folder folder;
    std::string top = folder.uri("top.sp");
    std::string text = "* many cells\n";
    for (int n = 0; n < 40; ++n) {
        text += ".subckt cell" + std::to_string(n) + " a b\nr1 a b\n+ 1k\n.ends\n";
    }
    text += ".end\n";
    auto starts = [&](const std::string& init) {
        Batch s;
        s.request("initialize", init);
        s.open(top, text);
        auto folds = s.request("textDocument/foldingRange", document(top));
        Answers a = s.run();
        std::vector<std::uint64_t> found;
        for (const Value& fold : a.result(folds).elements()) {
            found.push_back(natural_of(fold["startLine"]));
        }
        std::sort(found.begin(), found.end());
        return found;
    };
    std::vector<std::uint64_t> subckts;
    for (std::uint64_t n = 0; n < 40; ++n) subckts.push_back(1 + 4 * n);
    // no limit: each subckt and each statement
    EXPECT_EQ(starts("{}").size(), 80u);
    // the limit that the client prefers: the 40 subckts, to the last one
    std::string client =
        R"("capabilities": {"textDocument": {"foldingRange": {"rangeLimit": 50}}})";
    EXPECT_EQ(starts("{" + client + "}"), subckts);
    // the limit of the editor, which its extension knows, comes first
    EXPECT_EQ(
        starts("{" + client + R"(, "initializationOptions": {"foldingRangeLimit": 100}})").size(),
        80u);
}

// The uses of a subckt with many X lines come in a time that grows with their
// number, not with its square: each place is given once, and is looked up by
// its text, not compared with every place before it.
TEST(LspSession, ManyUsesOfANameAreListedInTime) {
    Folder folder;
    std::string top = folder.uri("top.sp");
    const std::size_t lines = 30000;
    std::string text = "* many uses\n.subckt cell a b\nr1 a b 1k\n.ends\n";
    for (std::size_t n = 0; n < lines; ++n) {
        text += "x" + std::to_string(n) + " n" + std::to_string(n) + " out cell\n";
    }
    text += ".end\n";
    Batch s;
    s.open(top, text);
    auto uses = s.at("textDocument/references", top, 1, 9);
    auto started = std::chrono::steady_clock::now();
    Answers a = s.run();
    // the definition, and each X line
    EXPECT_EQ(a.result(uses).elements().size(), lines + 1);
    // (30000 places took 66 s when each was compared with all before it)
    EXPECT_LT(std::chrono::steady_clock::now() - started, time_limit(20s));
}
