// Sessions of the language server: the trees of the calls between the cells
// and of the nets through them, and the marks of the uses of a name.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <tuple>
#include <vector>

#include "lsp_harness.h"

using namespace lsp_test;

namespace {

const char* const kCallsTop = "* a tree of cells\n"
                              ".include 'cells.inc'\n"
                              ".subckt buf a y\n"
                              "xa a n inv\n"
                              "xb n y inv\n"
                              ".ends buf\n"
                              "x1 in mid buf\n"
                              "x2 mid out inv wn=2u\n"
                              "x3 out o2 buf\n"
                              "x9 o2 o3 nosuch\n"
                              ".end\n";

// A call as (name, detail, the lines of its X lines)
using Call = std::tuple<std::string, std::string, std::vector<std::uint64_t>>;
using Calls = std::vector<Call>;

// Each call of `answer`; `end` is `to` for outgoing calls and `from` for
// incoming ones
Calls calls(const Value& answer, const std::string& end) {
    EXPECT_EQ(answer.kind(), Value::Kind::Array) << "a list of calls: " << text_of(answer);
    Calls found;
    for (const Value& call : answer.elements()) {
        std::vector<std::uint64_t> lines;
        for (const Value& range : call["fromRanges"].elements()) {
            lines.push_back(natural_of(range["start"]["line"]));
        }
        found.emplace_back(string_of(call[end]["name"]), string_of(call[end]["detail"]), lines);
    }
    return found;
}

// The params of a request about the entry `item`
std::string about(const Value& item) { return R"({"item": )" + text_of(item) + "}"; }

// A session on the deck of the call tree, for an editor that asks for the X
// lines of the tree by name, or not
Batch calls_session(const std::string& top, bool by_line) {
    Batch s;
    std::string options = R"({"initializationOptions": {"callHierarchyInstances": )";
    s.request("initialize", options + (by_line ? "true" : "false") + "}}");
    s.open(top, kCallsTop);
    return s;
}

std::string configuration(bool by_line) {
    return std::string(R"({"settings": {"callHierarchyInstances": )") +
           (by_line ? "true" : "false") + "}}";
}

} // namespace

// The call tree: what the X lines of the top level and of a subckt call, with
// the number of the lines, and what calls a subckt.
TEST(LspTrees, TheCallTreeListsWhatACellCallsAndWhatCallsIt) {
    Folder folder;
    std::string top = folder.uri("top.sp");
    std::string cells = folder.uri("cells.inc");
    Value top_item;
    Value buf_item;
    {
        Batch s;
        s.open(top, kCallsTop);
        // on a line of the top level; on `buf` of an X line
        auto at_top = s.at("textDocument/prepareCallHierarchy", top, 1, 3);
        auto at_buf = s.at("textDocument/prepareCallHierarchy", top, 6, 11);
        Answers a = s.run();
        top_item = a.result(at_top)[0];
        buf_item = a.result(at_buf)[0];
    }
    EXPECT_EQ(top_item["name"], json_of(R"("top.sp")"));
    EXPECT_EQ(top_item["detail"], json_of(R"("top level")"));
    EXPECT_EQ(buf_item["name"], json_of(R"("buf")"));
    EXPECT_EQ(buf_item["detail"], json_of(R"("a y")"));
    EXPECT_EQ(buf_item["selectionRange"]["start"], json_of(R"({"line": 2, "character": 8})"));

    Value inv_item;
    {
        Batch s;
        s.open(top, kCallsTop);
        auto from_top = s.request("callHierarchy/outgoingCalls", about(top_item));
        auto from_buf = s.request("callHierarchy/outgoingCalls", about(buf_item));
        auto to_buf = s.request("callHierarchy/incomingCalls", about(buf_item));
        Answers a = s.run();
        EXPECT_EQ(calls(a.result(from_top), "to"), (Calls{{"buf", "×2", {6, 8}},
                                                          {"inv", "×1", {7}},
                                                          {"nosuch", "×1, no definition", {9}}}));
        EXPECT_EQ(calls(a.result(from_buf), "to"), (Calls{{"inv", "×2", {3, 4}}}));
        EXPECT_EQ(calls(a.result(to_buf), "from"), (Calls{{"top.sp", "×2", {6, 8}}}));
        // `inv` is defined in the included file, and both cells call it
        inv_item = a.result(from_buf)[0]["to"];
    }
    EXPECT_EQ(inv_item["uri"], json_of(json_string(cells)));
    Batch s;
    s.open(top, kCallsTop);
    auto to_inv = s.request("callHierarchy/incomingCalls", about(inv_item));
    Answers a = s.run();
    EXPECT_EQ(calls(a.result(to_inv), "from"),
              (Calls{{"buf", "×2", {3, 4}}, {"top.sp", "×1", {7}}}));
}

// A netlist split in parts (`netlist-lsp split`): a part that is open alone
// is read in the whole netlist, which `big.split.sp` includes, so a subckt
// called in one part is defined in another, and the call tree goes through
// the parts.
TEST(LspTrees, APartOfASplitIsReadInTheWholeNetlist) {
    Folder folder;
    folder.write("big.split.sp", "* title\n"
                                 ".include 'big.split.001.sp'\n"
                                 ".include 'big.split.002.sp'\n"
                                 ".end\n");
    const char* first = "* the first part\n"
                        ".subckt inv a y\n"
                        "m1 y a 0 0 nch\n"
                        ".ends inv\n"
                        ".subckt buf a y\n"
                        "x1 a m inv\n"
                        "x2 m y inv\n"
                        ".ends buf\n";
    const char* second = "* the second part\n"
                         "xb in out buf\n"
                         "xi in out2 inv\n";
    folder.write("big.split.001.sp", first);
    folder.write("big.split.002.sp", second);
    std::string part1 = folder.uri("big.split.001.sp");
    std::string part2 = folder.uri("big.split.002.sp");

    Value buf_item;
    {
        Batch s;
        s.open(part2, second);
        auto definition = s.at("textDocument/definition", part2, 1, 11);
        auto at_buf = s.at("textDocument/prepareCallHierarchy", part2, 1, 11);
        auto at_top = s.at("textDocument/prepareCallHierarchy", part2, 1, 0);
        Answers a = s.run();
        EXPECT_EQ(a.result(definition)["uri"], json_of(json_string(part1)));
        EXPECT_EQ(a.result(definition)["range"]["start"],
                  json_of(R"({"line": 4, "character": 8})"));
        buf_item = a.result(at_buf)[0];
        EXPECT_EQ(buf_item["name"], json_of(R"("buf")"));
        EXPECT_EQ(buf_item["uri"], json_of(json_string(part1)));
        Batch again;
        again.open(part2, second);
        auto from_top = again.request("callHierarchy/outgoingCalls", about(a.result(at_top)[0]));
        Answers b = again.run();
        EXPECT_EQ(calls(b.result(from_top), "to"), (Calls{{"buf", "×1", {1}}, {"inv", "×1", {2}}}));
    }
    // from the part that defines `buf`, the part that calls it
    Batch s;
    s.open(part1, first);
    auto to_buf = s.request("callHierarchy/incomingCalls", about(buf_item));
    auto from_buf = s.request("callHierarchy/outgoingCalls", about(buf_item));
    Answers a = s.run();
    EXPECT_EQ(calls(a.result(to_buf), "from"), (Calls{{"big.split.002.sp", "×1", {1}}}));
    EXPECT_EQ(calls(a.result(from_buf), "to"), (Calls{{"inv", "×2", {5, 6}}}));
}

// The editor can ask for the call tree by X line: each line is an entry with
// its name, and opens to the lines of the subckt that it calls (down) or to
// the lines that call its cell (up).
TEST(LspTrees, TheCallTreeListsEachXLineByItsName) {
    Folder folder;
    std::string top = folder.uri("top.sp");
    Value top_item;
    Value buf_item;
    {
        Batch s = calls_session(top, true);
        auto at_top = s.at("textDocument/prepareCallHierarchy", top, 1, 3);
        auto at_buf = s.at("textDocument/prepareCallHierarchy", top, 6, 11);
        Answers a = s.run();
        // the tree starts at a cell, as it does by cell
        top_item = a.result(at_top)[0];
        buf_item = a.result(at_buf)[0];
    }
    EXPECT_EQ(top_item["name"], json_of(R"("top.sp")"));
    EXPECT_EQ(buf_item["name"], json_of(R"("buf")"));

    Value x1;
    Value x9;
    Value xa;
    {
        Batch s = calls_session(top, true);
        auto from_top = s.request("callHierarchy/outgoingCalls", about(top_item));
        auto from_buf = s.request("callHierarchy/outgoingCalls", about(buf_item));
        auto to_buf = s.request("callHierarchy/incomingCalls", about(buf_item));
        Answers a = s.run();
        EXPECT_EQ(calls(a.result(from_top), "to"), (Calls{{"x1", "buf", {6}},
                                                          {"x2", "inv", {7}},
                                                          {"x3", "buf", {8}},
                                                          {"x9", "nosuch, no definition", {9}}}));
        EXPECT_EQ(calls(a.result(from_buf), "to"), (Calls{{"xa", "inv", {3}}, {"xb", "inv", {4}}}));
        EXPECT_EQ(calls(a.result(to_buf), "from"),
                  (Calls{{"x1", "in top.sp", {6}}, {"x3", "in top.sp", {8}}}));
        // an entry is its line, from its name to its subckt name: the two
        // lines of `buf` are two entries of the views of the editor
        x1 = a.result(from_top)[0]["to"];
        x9 = a.result(from_top)[3]["to"];
        xa = a.result(from_buf)[0]["to"];
        EXPECT_EQ(x1["uri"], json_of(json_string(top)));
        EXPECT_EQ(x1["kind"], json_of("19"));
        EXPECT_EQ(x1["range"], json_of(R"({"start": {"line": 6, "character": 0},
                                        "end": {"line": 6, "character": 13}})"));
        EXPECT_EQ(x1["selectionRange"], json_of(R"({"start": {"line": 6, "character": 0},
                                                 "end": {"line": 6, "character": 2}})"));
        EXPECT_NE(x1["range"], a.result(from_top)[2]["to"]["range"]);
    }
    {
        Batch s = calls_session(top, true);
        auto below_x1 = s.request("callHierarchy/outgoingCalls", about(x1));
        auto above_x1 = s.request("callHierarchy/incomingCalls", about(x1));
        auto below_xa = s.request("callHierarchy/outgoingCalls", about(xa));
        auto above_xa = s.request("callHierarchy/incomingCalls", about(xa));
        auto below_x9 = s.request("callHierarchy/outgoingCalls", about(x9));
        Answers a = s.run();
        // below `x1` is what `buf` holds; nothing calls the top level
        EXPECT_EQ(calls(a.result(below_x1), "to"), (Calls{{"xa", "inv", {3}}, {"xb", "inv", {4}}}));
        EXPECT_EQ(calls(a.result(above_x1), "from"), Calls{});
        // `inv` holds no X line; above `xa` are the lines that call `buf`
        EXPECT_EQ(calls(a.result(below_xa), "to"), Calls{});
        EXPECT_EQ(calls(a.result(above_xa), "from"),
                  (Calls{{"x1", "in top.sp", {6}}, {"x3", "in top.sp", {8}}}));
        EXPECT_EQ(calls(a.result(below_x9), "to"), Calls{});
    }
    // the editor changes its mind without a new session: an entry of the
    // lines opens by cell, and one of the cells by line
    {
        Batch s = calls_session(top, true);
        s.notify("workspace/didChangeConfiguration", configuration(false));
        auto by_cell = s.request("callHierarchy/outgoingCalls", about(x1));
        Answers a = s.run();
        EXPECT_EQ(calls(a.result(by_cell), "to"), (Calls{{"inv", "×2", {3, 4}}}));
    }
    {
        Batch s = calls_session(top, false);
        s.notify("workspace/didChangeConfiguration", configuration(true));
        auto by_line = s.request("callHierarchy/outgoingCalls", about(buf_item));
        Answers a = s.run();
        EXPECT_EQ(calls(a.result(by_line), "to"), (Calls{{"xa", "inv", {3}}, {"xb", "inv", {4}}}));
    }
    // a text that no longer has the line: no answer for its entry
    Batch s;
    s.open(top, replaced(kCallsTop, "x1 in mid buf", "r1 in mid 1k"));
    auto gone = s.request("callHierarchy/outgoingCalls", about(x1));
    Answers a = s.run();
    EXPECT_TRUE(a.result(gone).is_null());
}

// The places of the document that name what the cursor is on: the editor
// marks them all, the definition as the place that is written.
TEST(LspTrees, TheUsesOfTheNameUnderTheCursorAreMarked) {
    const char* marked = "* the uses of a name in its document\n"
                         ".param wn=1u half='wn/2'\n"
                         ".subckt inv a y vdd\n"
                         "m1 y a 0 0 nch w=wn\n"
                         "r1 a y 'half*1k'\n"
                         ".ends inv\n"
                         "x1 in out vdd inv\n"
                         "x2 out o2 vdd inv\n"
                         "r9 out 0 1k\n"
                         ".end\n";
    Folder folder;
    std::string top = folder.uri("top.sp");
    Batch s;
    s.open(top, marked);
    auto parameter = s.at("textDocument/documentHighlight", top, 3, 17);
    auto subckt = s.at("textDocument/documentHighlight", top, 6, 15);
    auto net = s.at("textDocument/documentHighlight", top, 8, 4);
    auto port = s.at("textDocument/documentHighlight", top, 4, 3);
    auto nothing = s.at("textDocument/documentHighlight", top, 0, 3);
    Answers a = s.run();
    // each mark as (line, column, kind: 3 where the name is defined)
    using Marks = std::vector<std::tuple<std::uint64_t, std::uint64_t, std::uint64_t>>;
    auto marks = [&](std::uint64_t id) {
        EXPECT_EQ(a.result(id).kind(), Value::Kind::Array) << "marks";
        Marks found;
        for (const Value& mark : a.result(id).elements()) {
            const Value& start = mark["range"]["start"];
            found.emplace_back(natural_of(start["line"]), natural_of(start["character"]),
                               natural_of(mark["kind"]));
        }
        std::sort(found.begin(), found.end());
        return found;
    };
    // `wn`: its `.param`, its use in the same statement and in the subckt
    EXPECT_EQ(marks(parameter), (Marks{{1, 7, 3}, {1, 19, 2}, {3, 17, 2}}));
    // `inv`: the `.subckt` line and the two X lines
    EXPECT_EQ(marks(subckt), (Marks{{2, 8, 3}, {6, 14, 2}, {7, 14, 2}}));
    // the net `out` of the top level: three places
    EXPECT_EQ(marks(net), (Marks{{6, 6, 2}, {7, 3, 2}, {8, 3, 2}}));
    // the port `a` in its subckt: the header and two nodes
    EXPECT_EQ(marks(port), (Marks{{2, 12, 3}, {3, 5, 2}, {4, 3, 2}}));
    EXPECT_TRUE(a.result(nothing).is_null());
}

namespace {

const char* const kNets = "* nets through cells\n"
                          ".global vcc\n"
                          ".subckt nand2 a b y vdd vss\n"
                          "mp1 y a vdd vdd pch\n"
                          "mn1 y a n1 vss nch\n"
                          "mn2 n1 b vss vss nch\n"
                          "r9 vcc y 1k\n"
                          ".ends nand2\n"
                          ".subckt latch s r q qb vdd vss\n"
                          "x1 s qb q vdd vss nand2\n"
                          "x2 r q qb vdd vss nand2\n"
                          ".ends latch\n"
                          ".model nch nmos level=1\n"
                          ".model pch pmos level=1\n"
                          "xl set rst out outb vdd 0 latch\n"
                          "xg out en gated vdd 0 nand2\n"
                          "c1 out 0 1f\n"
                          "r1 vcc out 1k\n"
                          ".end\n";

// A step as (name, detail, line, column)
using Step = std::tuple<std::string, std::string, std::uint64_t, std::uint64_t>;
using Steps = std::vector<Step>;

Steps steps(const Value& answer) {
    EXPECT_EQ(answer.kind(), Value::Kind::Array) << text_of(answer);
    Steps found;
    for (const Value& item : answer.elements()) {
        const Value& start = item["selectionRange"]["start"];
        found.emplace_back(string_of(item["name"]), string_of(item["detail"]),
                           natural_of(start["line"]), natural_of(start["character"]));
    }
    return found;
}

} // namespace

// A net goes on below its cell, in each subckt that an X line gives it to as
// a port: its uses are the places of all of them. A name of `.global` is one
// net in every cell. The tree of a net steps through one X line at a time,
// down and up.
TEST(LspTrees, ANetIsFollowedThroughTheCells) {
    Folder folder;
    std::string top = folder.uri("top.sp");
    Value out_item;
    {
        Batch s;
        s.open(top, kNets);
        auto uses = [&](std::uint32_t line, std::uint32_t character) {
            return s.request("textDocument/references",
                             position_params(top, line, character, false));
        };
        auto out = uses(16, 3);
        auto vcc = uses(17, 3);
        auto root = s.at("textDocument/prepareTypeHierarchy", top, 16, 3);
        Answers a = s.run();
        using Starts = std::vector<std::pair<std::uint64_t, std::uint64_t>>;
        auto starts = [&](std::uint64_t id) {
            Starts found;
            for (const Value& location : a.result(id).elements()) {
                const Value& start = location["range"]["start"];
                found.emplace_back(natural_of(start["line"]), natural_of(start["character"]));
            }
            std::sort(found.begin(), found.end());
            return found;
        };
        // `out` of the top level; `q` of `latch` (by `xl`), then `y` and `b`
        // of `nand2` (by `x1` and `x2`); `a` of `nand2` (by `xg`)
        EXPECT_EQ(starts(out), (Starts{{3, 4},
                                       {3, 6},
                                       {4, 4},
                                       {4, 6},
                                       {5, 7},
                                       {6, 7},
                                       {9, 8},
                                       {10, 5},
                                       {14, 11},
                                       {15, 3},
                                       {16, 3},
                                       {17, 7}}));
        // the `.global` line, the subckt with no port of the name, the top
        EXPECT_EQ(starts(vcc), (Starts{{1, 8}, {6, 3}, {17, 3}}));
        out_item = a.result(root)[0];
    }
    EXPECT_EQ(out_item["name"], json_of(R"("out")"));
    EXPECT_EQ(out_item["detail"], json_of(R"("top level of top.sp")"));

    auto ask = [&](const std::string& method, const Value& item) {
        Batch s;
        s.open(top, kNets);
        auto id = s.request(method, about(item));
        return Value(s.run().result(id));
    };
    Value below_out = ask("typeHierarchy/subtypes", out_item);
    EXPECT_EQ(steps(below_out),
              (Steps{{"q", "xl: port of latch", 8, 18}, {"a", "xg: port of nand2", 2, 14}}));
    Value below_q = ask("typeHierarchy/subtypes", below_out[0]);
    EXPECT_EQ(steps(below_q),
              (Steps{{"y", "x1: port of nand2", 2, 18}, {"b", "x2: port of nand2", 2, 16}}));
    // up from `y` of `nand2`: the net of each X line that calls it
    EXPECT_EQ(steps(ask("typeHierarchy/supertypes", below_q[0])),
              (Steps{{"q", "x1 in latch", 9, 8},
                     {"qb", "x2 in latch", 10, 7},
                     {"gated", "xg in top.sp", 15, 10}}));
    // nothing is above a net of the top level
    EXPECT_EQ(ask("typeHierarchy/supertypes", out_item), json_of("[]"));
}
