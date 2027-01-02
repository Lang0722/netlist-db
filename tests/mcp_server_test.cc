// The MCP server (mcp/server.h): its messages, the way to open a netlist, and which netlist a tool
// is about. What the tools themselves answer: tests/agent_*_test.cc.
#include "mcp/server.h"

#include <gtest/gtest.h>

#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "agent_kit.h"

using namespace agent_kit;
using spice::mcp::Server;
using spice::query::to_json;
using std::string;

namespace {

// The server that a client has started in the folder of the example
class Client {
  public:
    explicit Client(const string& file = "", const string& folder = folder_of_example())
        : server(folder, file) {}

    static string folder_of_example() {
        return std::filesystem::path(example()).parent_path().string();
    }
    // The result of a request; it has to have one
    Json result(const string& method, const string& params = "{}") {
        const Json answer = json_of(server.answer(R"({"jsonrpc":"2.0","id":7,"method":")" + method +
                                                  R"(","params":)" + params + "}"));
        EXPECT_EQ(string_of(answer["jsonrpc"]), "2.0");
        EXPECT_EQ(to_json(answer["id"]), "7");
        EXPECT_TRUE(answer.has("result")) << to_json(answer);
        return answer["result"];
    }
    // The text that a tool answers with. `is_error`: what it has to say of itself
    string text(const string& tool, const string& arguments, bool is_error) {
        const Json answer = result("tools/call", R"({"name":"circuit_)" + tool +
                                                     R"(","arguments":)" + arguments + "}");
        const Json& content = answer["content"];
        EXPECT_EQ(content.elements().size(), 1u);
        EXPECT_EQ(string_of(content[0]["type"]), "text");
        EXPECT_EQ(answer["isError"].boolean(), is_error) << string_of(content[0]["text"]);
        return string_of(content[0]["text"]);
    }
    string say(const string& tool, const string& arguments = "{}") {
        return text(tool, arguments, false);
    }
    string refuse(const string& tool, const string& arguments = "{}") {
        return text(tool, arguments, true);
    }

    Server server;
};

string first_line(const string& text) { return text.substr(0, text.find('\n')); }

} // namespace

TEST(McpServer, TheVersionsOfTheProtocol) {
    Client client;
    for (const auto& [asked, answered] : std::map<string, string>{{"2025-11-25", "2025-11-25"},
                                                                  {"2025-06-18", "2025-06-18"},
                                                                  {"2025-03-26", "2025-03-26"},
                                                                  {"2024-11-05", "2024-11-05"},
                                                                  {"2031-01-01", "2025-11-25"}}) {
        const Json hello =
            client.result("initialize", R"({"protocolVersion":")" + asked +
                                            R"(","capabilities":{},"clientInfo":{"name":"t"}})");
        EXPECT_EQ(string_of(hello["protocolVersion"]), answered);
        EXPECT_EQ(string_of(hello["serverInfo"]["name"]), "netlist-db");
        EXPECT_NE(string_of(hello["serverInfo"]["version"]), "");
        EXPECT_TRUE(hello["capabilities"].has("tools"));
    }
}

// Some clients give a model only the first 2,000 letters
TEST(McpServer, WhatAnAgentIsToldFirst) {
    for (const string file : {"", "ldo.sp"}) {
        Client client(file);
        const string text = string_of(client.result("initialize")["instructions"]);
        EXPECT_TRUE(starts_with(text, file.empty() ? "Open a netlist with circuit_open, or name "
                                                   : "The netlist " + example() + " is open. "))
            << text;
        EXPECT_PARTS(text, string(spice::agent::about_the_tools()));
        EXPECT_LT(text.size(), 2000u);
    }
}

TEST(McpServer, MessagesThatAreNoRequest) {
    Client client;
    const auto code_of = [&](const string& message, const string& id) {
        const Json answer = json_of(client.server.answer(message));
        EXPECT_EQ(to_json(answer["id"]), id) << message;
        EXPECT_NE(string_of(answer["error"]["message"]), "") << message;
        return to_json(answer["error"]["code"]);
    };
    EXPECT_EQ(client.server.answer(R"({"jsonrpc":"2.0","method":"notifications/initialized"})"),
              "");
    EXPECT_EQ(client.server.answer(R"({"jsonrpc":"2.0","id":3,"result":{}})"), "");
    EXPECT_EQ(client.server.answer(R"({"jsonrpc":"2.0","id":"a","method":"ping"})"),
              R"({"jsonrpc":"2.0","id":"a","result":{}})");
    EXPECT_EQ(code_of("{", "null"), "-32700");
    EXPECT_EQ(code_of("[]", "null"), "-32600");
    EXPECT_EQ(code_of(R"({"id":4})", "4"), "-32600");
    // (newer clients ask this first, and go on with `initialize` then)
    EXPECT_EQ(code_of(R"({"id":"b","method":"server/discover"})", "\"b\""), "-32601");
    EXPECT_EQ(code_of(R"({"id":5,"method":"tools/call","params":{"name":"circuit_nix"}})", "5"),
              "-32602");
    EXPECT_EQ(client.server.answer(R"([{"id":1,"method":"ping"},{"method":"x"},)"
                                   R"({"id":2,"method":"ping"}])"),
              R"([{"jsonrpc":"2.0","id":1,"result":{}},{"jsonrpc":"2.0","id":2,"result":{}}])");
    EXPECT_EQ(client.server.answer(R"([{"method":"x"}])"), "");
}

TEST(McpServer, TheToolsOfTheLibraryAndTheOneThatOpensANetlist) {
    Client client;
    const Json list = client.result("tools/list")["tools"];
    Texts names, needed;
    for (const Json& tool : list.elements()) {
        const string name = string_of(tool["name"]);
        names.push_back(name);
        EXPECT_NE(string_of(tool["description"]), "") << name;
        const Json& schema = tool["inputSchema"];
        EXPECT_EQ(string_of(schema["type"]), "object") << name;
        EXPECT_EQ(schema["properties"].has("netlist"), name != "circuit_open") << name;
        for (const Json& one : schema["required"].elements()) {
            needed.push_back(name + " " + string_of(one));
        }
        const bool is_writing = name == "circuit_save_cell";
        EXPECT_EQ(tool["annotations"]["readOnlyHint"].boolean(), !is_writing) << name;
        EXPECT_EQ(tool["annotations"].has("destructiveHint"), is_writing) << name;
    }
    Texts expected = {"circuit_open"};
    for (const auto& tool : spice::agent::tools()) expected.emplace_back(tool.name);
    EXPECT_EQ(names, expected);
    EXPECT_EQ(needed,
              (Texts{"circuit_open file", "circuit_net net", "circuit_trace net",
                     "circuit_find text", "circuit_compare file", "circuit_save_cell file"}));
}

TEST(McpServer, TheNetlistThatACallIsAbout) {
    Client client;
    const string gate = R"({"net":"XLDO.gate"})",
                 other = R"("netlist":"../../agent/test/virtuoso.sp")";
    const string none = "No netlist is open. Open one with circuit_open, or name its file in the "
                        "argument netlist.";
    EXPECT_EQ(client.refuse("net", gate), none);
    // (a file that cannot be read does not become the open one)
    EXPECT_PARTS(client.refuse("net", R"({"net":"a","netlist":"none.sp"})"), "none.sp");
    EXPECT_EQ(client.refuse("net", gate), none);
    EXPECT_EQ(first_line(client.say("open", R"({"file":"ldo.sp"})")), "Netlist: " + example());
    const string told = client.say("net", gate);
    EXPECT_EQ(first_line(told), "XLDO.gate, all that is on it in all levels:");
    // another one, for this call alone
    EXPECT_EQ(first_line(client.say("net", R"({"net":"xi0.net3",)" + other + "}")),
              "xi0.net3, all that is on it in all levels:");
    EXPECT_EQ(client.say("net", gate), told);
    EXPECT_EQ(client.say("net", R"({"net":"XLDO.gate","netlist":""})"), told);
    EXPECT_EQ(client.say("net", R"({"net":"XLDO.gate","netlist":"./ldo.sp"})"), told);
    EXPECT_PARTS(client.refuse("net", R"({"net":"a","netlist":"none.sp"})"), "none.sp");
    // When several were opened, an answer says which one it is about
    client.say("open", R"({"file":"../../agent/test/virtuoso.sp"})");
    EXPECT_TRUE(starts_with(client.say("net", R"({"net":"xi0.net3"})"),
                            "(About " + virtuoso() + ", which was opened last.)\nxi0.net3, all"));
    EXPECT_EQ(client.say("net", R"({"net":"XLDO.gate","netlist":"ldo.sp"})"), told);
}

TEST(McpServer, ANetlistThatIsNamedOrOpenFromTheStart) {
    Client named;
    EXPECT_PARTS(named.say("overview", R"({"netlist":"ldo.sp"})"), "50 transistors, 8 cells.");
    EXPECT_PARTS(named.say("overview"), "50 transistors, 8 cells."); // (there is no other one)
    Client started("ldo.sp");
    EXPECT_PARTS(started.say("overview"), "50 transistors, 8 cells.");
    Client gone("none.sp");
    EXPECT_PARTS(gone.refuse("overview"), "none.sp");
}

TEST(McpServer, TheWaysToOpenANetlist) {
    const Written deck(
        ".lib 'pdk.lib' tt\nr1 a 0 rsh\nx1 a 0 load\nv1 a 0 1\n.end\n",
        {{"pdk.lib", "* pdk\n.lib tt\n.param rsh=1k\n.endl tt\n.lib ss\n.param rsh=2k\n.endl ss\n"},
         {"cells.sp", ".subckt load a b\nr1 a b 3k\n.ends\n"},
         {"part.inc", "r1 a 0 4k\nr2 a 0 5k\n"}});
    Client client("", deck.folder.path().string());
    const auto open = [&](const string& more) {
        return client.say("open", R"({"file":"deck.sp")" + more + "}");
    };
    EXPECT_PARTS(open(""), "\n3 r1 a 0 r=1k\n", "1 error,");
    for (const char* section : {"tt=ss", " TT = ss ", "pdk.lib:tt=ss"}) {
        EXPECT_PARTS(open(string(R"(,"sections":[")") + section + "\"]"), "\n3 r1 a 0 r=2k\n");
    }
    EXPECT_PARTS(open(R"(,"more":["cells.sp"])"), "\n3 r1 a 0 r=1k\n", "0 errors,",
                 "load: 0 transistors");
    EXPECT_PARTS(client.say("open", R"({"file":"part.inc","has_title":false})"), "1 r1 a 0 r=4k\n");
    EXPECT_PARTS(client.say("open", R"({"file":"part.inc","has_title":true})"), "2 r2 a 0 r=5k\n");
    for (const auto& [given, why] : Files{
             {R"("sections":["ss"])", "ss is no section for another one: write tt=ss."},
             {R"("sections":["ff=ss"])", "No .lib line of it takes the section ff. "},
             {R"("more":["none.sp"])", "There is no file " + deck.folder.file("none.sp") + "."},
             {R"("corner":"ss")", "There is no argument corner here. There are: file, sections, "},
             {R"("point":0)", "point has to be a whole number from 1 on."}}) {
        EXPECT_PARTS(client.refuse("open", R"({"file":"deck.sp",)" + given + "}"), why);
    }
    EXPECT_EQ(client.refuse("open"), "file is missing.");
}

TEST(McpServer, TheListingOfASimulation) {
    const Written folder(
        "", {{"ldo.sp", read_file(example())}, {"runs/a.lis", read_file(example_listing())}});
    Client client("", folder.folder.path().string());
    const string listing = folder.folder.file("runs/a.lis");
    EXPECT_PARTS(client.say("open", R"({"file":"ldo.sp"})"), "No operating point of a simulation");
    EXPECT_PARTS(client.say("open", R"({"file":"ldo.sp","results":"runs/a.lis"})"),
                 "Operating point: " + listing + ", 25 °C");
    EXPECT_PARTS(client.say("net", R"({"net":"XLDO.gate"})"), "operating point: 144.33u");
    const string other = client.say("open", R"({"file":"ldo.sp","results":"ldo.sp"})");
    EXPECT_TRUE(
        starts_with(other, folder.folder.file("ldo.sp") +
                               " is not used. The file has no operating point.\n\nNetlist: "))
        << other;
}

TEST(McpServer, EachMessageIsALine) {
    Client client("ldo.sp");
    std::istringstream input("{\"id\":1,\"method\":\"ping\"}\r\n\n"
                             "{\"method\":\"notifications/initialized\"}\n"
                             "{\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":"
                             "\"circuit_text\",\"arguments\":{\"path\":\"inv\"}}}");
    std::ostringstream output;
    client.server.run(input, output);
    const Texts lines = lines_of(output.str());
    ASSERT_EQ(lines.size(), 2u) << output.str();
    EXPECT_EQ(lines[0], R"({"jsonrpc":"2.0","id":1,"result":{}})");
    EXPECT_PARTS(string_of(json_of(lines[1])["result"]["content"][0]["text"]), "ldo.sp:12 to 15\n",
                 "\n    12\t.subckt inv ");
}
