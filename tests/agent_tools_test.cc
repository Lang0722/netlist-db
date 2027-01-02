// The table of the tools for an agent, their arguments, and how an answer is written.
#include <gtest/gtest.h>

#include <map>
#include <regex>
#include <string>

#include "agent/tools.h"
#include "agent/words.h"
#include "agent_kit.h"

using namespace agent_kit;
using spice::agent::Argument;
using spice::agent::Tool;
using std::string;

namespace {

string schema_of(const Tool& tool) {
    spice::query::JsonWriter out;
    spice::agent::write_schema(out, tool.arguments);
    return out.take();
}

} // namespace

TEST(AgentTools, EachSaysWhichOfItsArgumentsAreFilesAndWhetherItWritesOne) {
    Texts names, files;
    for (const Tool& tool : spice::agent::tools()) {
        names.emplace_back(tool.name);
        // each can be asked about another netlist than the open one
        EXPECT_EQ(string(tool.arguments.back().name), "netlist");
        EXPECT_EQ(tool.arguments.back().file, Argument::File::Read);
        for (const Argument& one : tool.arguments) {
            EXPECT_FALSE(string(one.about).empty()) << tool.name << " " << one.name;
            if (one.file == Argument::File::None || &one == &tool.arguments.back()) continue;
            files.push_back(string(tool.name) + " " + one.name +
                            (one.file == Argument::File::Written ? " written" : " read"));
        }
        const bool is_writer = string(tool.name) == "circuit_save_cell";
        EXPECT_EQ(tool.writes(), is_writer) << tool.name;
    }
    EXPECT_EQ(names, (Texts{"circuit_overview", "circuit_level", "circuit_net", "circuit_trace",
                            "circuit_find", "circuit_devices", "circuit_values", "circuit_checks",
                            "circuit_compare", "circuit_text", "circuit_save_cell"}));
    EXPECT_EQ(files, (Texts{"circuit_compare file read", "circuit_save_cell file written"}));
    EXPECT_EQ(spice::agent::tool_named("circuit_nix"), nullptr);
}

TEST(AgentTools, TheSchemaOfTheArguments) {
    EXPECT_EQ(schema_of(*spice::agent::tool_named("circuit_overview")),
              R"({"type":"object","properties":{"first":{"type":"integer","minimum":1,)"
              R"("description":"Of a netlist with very many cells: only these, from this one on, )"
              R"(by size"},"netlist":{"type":"string","description":"The file of another netlist )"
              R"(than the open one, such as a testbench"}},"required":[],)"
              R"("additionalProperties":false})");
    const Json trace = json_of(schema_of(*spice::agent::tool_named("circuit_trace")));
    std::map<string, string> types;
    for (const auto& [name, one] : trace["properties"].members())
        types[name] = string_of(one["type"]);
    EXPECT_EQ(types, (std::map<string, string>{{"net", "string"},
                                               {"path", "string"},
                                               {"direction", "string"},
                                               {"to", "string"},
                                               {"depth", "integer"},
                                               {"through_registers", "boolean"},
                                               {"first", "integer"},
                                               {"netlist", "string"}}));
    EXPECT_EQ(to_json(trace["required"]), R"(["net"])");
    const Json save = json_of(schema_of(*spice::agent::tool_named("circuit_save_cell")));
    EXPECT_EQ(string_of(save["properties"]["cells"]["type"]), "array");
    EXPECT_EQ(string_of(save["properties"]["cells"]["items"]["type"]), "string");
}

TEST(AgentTools, ArgumentsThatDoNotFit) {
    Desk desk(example());
    const std::vector<std::pair<Texts, string>> wrong = {
        {{"net", "{}"}, "net is missing."},
        {{"net", R"({"net": ""})"}, "net is missing."},
        {{"net", R"({"net": {}})"}, "net has to be a text."},
        {{"level", R"({"name": "XLDO"})"}, "There is no argument name here"},
        {{"overview", R"({"path": ""})"}, "There is no argument path here"},
        {{"level", R"({"first": 0})"}, "first has to be a whole number from 1 on."},
        {{"level", R"({"first": 2.5})"}, "first has to be a whole number from 1 on."},
        {{"level", R"({"only": [{}]})"}, "only has to be a list of texts."},
        {{"trace", R"({"net": "vcore", "through_registers": "yes"})"},
         "through_registers has to be true or false."},
    };
    for (const auto& [call, fault] : wrong) {
        EXPECT_TRUE(starts_with(desk.refuse(call[0], call[1]), fault))
            << call[1] << ": " << desk.refuse(call[0], call[1]);
    }
    // A name can be a number. null is as if it was not given, and so are the empty texts of a
    // list. One text stands for a list of one
    EXPECT_TRUE(starts_with(desk.say("net", R"({"net": 0})"), "0 (ground)"));
    EXPECT_EQ(desk.say("level", R"({"path": null})"), desk.say("level"));
    EXPECT_EQ(desk.say("level", R"({"only": ["", " "]})"), desk.say("level"));
    EXPECT_EQ(desk.say("values", R"({"path": "XOSC.XBUF", "names": "wn"})"),
              desk.say("values", R"({"path": "XOSC.XBUF", "names": ["wn"]})"));
}

TEST(AgentTools, TheNetlistThatACallNames) {
    using spice::agent::netlist_of;
    EXPECT_EQ(netlist_of(json_of("{}"), "/work"), "");
    EXPECT_EQ(netlist_of(json_of(R"({"netlist":" "})"), "/work"), "");
    EXPECT_EQ(netlist_of(json_of(R"({"netlist":"tb/../ldo.sp"})"), "/work"), "/work/ldo.sp");
    EXPECT_EQ(netlist_of(json_of(R"({"netlist":"/a/./tb.sp"})"), "/work"), "/a/tb.sp");
    if (const char* home = std::getenv("HOME")) {
        EXPECT_EQ(netlist_of(json_of(R"({"netlist":"~/tb.sp"})"), "/work"),
                  (std::filesystem::path(home) / "tb.sp").lexically_normal().string());
    }
}

// Some programs give a model only the first 2,000 letters of it
TEST(AgentTools, WhatAnAgentIsToldFirstIsShortAndNamesOnlyToolsThatExist) {
    const string about(spice::agent::about_the_tools());
    EXPECT_LT(about.size(), 2000u);
    const std::regex name("circuit_[a-z_]+");
    int count = 0;
    for (std::sregex_iterator one(about.begin(), about.end(), name), end; one != end; ++one) {
        EXPECT_NE(spice::agent::tool_named(one->str()), nullptr) << one->str();
        ++count;
    }
    EXPECT_GE(count, 5);
}

TEST(AgentTools, NumbersAsInANetlist) {
    using spice::agent::si;
    const std::vector<std::pair<double, string>> numbers = {
        {4e-6, "4u"},         {5e-7, "500n"},    {0, "0"},   {1.8, "1.8"},
        {-0.4025, "-402.5m"}, {2.2e6, "2.2meg"}, {16, "16"}, {9.9999999e-7, "1u"},
        {3e-19, "3.000e-19"}, {1e13, "10t"},     {NAN, "?"}};
    for (const auto& [x, text] : numbers) EXPECT_EQ(si(x), text) << x;
    EXPECT_EQ(si(1.23456789e-6), "1.23457u");
    EXPECT_EQ(si(1.23456789e-6, 3), "1.23u");
    EXPECT_EQ(spice::agent::plain(0.5, 4), "0.5");
    EXPECT_EQ(spice::agent::plain(1024, 6), "1024");
    EXPECT_EQ(spice::agent::whole(1234567), "1,234,567");
    EXPECT_EQ(spice::agent::count(1, "copy", "copies"), "1 copy");
    EXPECT_EQ(spice::agent::count(1200, "copy", "copies"), "1,200 copies");
    EXPECT_EQ(spice::agent::bytes(999), "999 B");
    EXPECT_EQ(spice::agent::bytes(1030), "1.03 kB");
    EXPECT_EQ(spice::agent::bytes(2500000), "2.5 MB");
}

TEST(AgentTools, AnAnswerHasAnEnd) {
    using spice::agent::cut;
    const string line(99, 'x');
    string text;
    for (int k = 0; k < 400; ++k) text += line + "\n";
    const string end = "\n… cut here: ask for a smaller part.";
    EXPECT_EQ(cut("short"), "short");
    // at the end of a line, or in the middle of one that is longer than an answer
    EXPECT_EQ(cut(text), text.substr(0, 29999) + end);
    EXPECT_EQ(cut(string(40000, 'y')), string(30000, 'y') + end);
}
