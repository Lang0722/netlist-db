#include "mcp/server.h"

#include <algorithm>
#include <filesystem>
#include <iterator>
#include <system_error>
#include <utility>
#include <vector>

#include "query/json_rpc.h"
#include "text/chars.h"

namespace spice::mcp {

using agent::Answer;
using agent::Argument;
using agent::Given;
using agent::Tool;
using query::JsonWriter;
using query::Value;
using std::string;
using std::string_view;
using Kind = Argument::Kind;
using File = Argument::File;

namespace {

// Of the protocol, the newest first
constexpr string_view kVersions[] = {"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"};

constexpr const char* kOpen = "circuit_open";
constexpr const char* kAboutOpen =
    "Opens a netlist, and tells what it is, as circuit_overview does. From then on the other tools "
    "are about it, until you open another one. It is not needed for one that you name in the "
    "argument netlist of a tool, unless it has to be read in another way: another corner, or with "
    "files that it does not include.";

const std::vector<Argument>& open_arguments() {
    static const std::vector<Argument> all = {
        {"file", Kind::Text,
         "The file that a simulator would read, or one that only defines cells; a DSPF, too", true,
         File::Read},
        {"sections", Kind::Texts,
         "Other sections of its libraries than it names itself, for another corner: tt=ss, or "
         "pdk.lib:tt=ss for one of several libraries"},
        {"more", Kind::Texts, "Files with cells or models that it uses and does not include", false,
         File::Read},
        {"results", Kind::Text,
         "The listing of a simulation (.lis) with its operating point. Without it: the one beside "
         "the netlist, if there is one",
         false, File::Read},
        {"point", Kind::Number, "Which of the operating points of the listing, from 1"},
        {"has_title", Kind::Yes,
         "Whether the first line of the file is a title. Without it: as HSPICE takes it. false for "
         "a file that other netlists include"},
    };
    return all;
}

void write_tool(JsonWriter& out, const char* name, const char* about,
                const std::vector<Argument>& arguments, bool is_writing) {
    out.begin_object();
    out.string("name", name);
    out.string("description", about);
    out.key("inputSchema");
    agent::write_schema(out, arguments);
    out.key("annotations");
    out.begin_object();
    out.boolean("readOnlyHint", !is_writing);
    // (the one that writes does not write over a file that somebody else has made)
    if (is_writing) out.boolean("destructiveHint", false);
    out.boolean("openWorldHint", false);
    out.end_object();
    out.end_object();
}

void write_tools(JsonWriter& out) {
    out.begin_object();
    out.key("tools");
    out.begin_array();
    write_tool(out, kOpen, kAboutOpen, open_arguments(), false);
    for (const Tool& tool : agent::tools()) {
        write_tool(out, tool.name, tool.about, tool.arguments, tool.writes());
    }
    out.end_array();
    out.end_object();
}

void write_answer(JsonWriter& out, const Answer& answer) {
    out.begin_object();
    out.key("content");
    out.begin_array();
    out.begin_object();
    out.string("type", "text");
    out.string("text", answer.text);
    out.end_object();
    out.end_array();
    out.boolean("isError", answer.is_error);
    out.end_object();
}

// `tt=ss`, `pdk.lib:tt=ss`
bool read_section(string_view text, LibOverride& section) {
    const std::size_t is = text.rfind('=');
    if (is == string_view::npos) return false;
    section.to = trim(text.substr(is + 1));
    text = text.substr(0, is);
    const std::size_t colon = text.rfind(':');
    if (colon != string_view::npos) section.file = trim(text.substr(0, colon));
    section.from = trim(colon == string_view::npos ? text : text.substr(colon + 1));
    return !section.from.empty() && !section.to.empty();
}

} // namespace

Server::Server(string folder, string_view file)
    : folder_(std::move(folder)), open_(file.empty() ? "" : agent::whole_path(folder_, file)) {}

void Server::run(std::istream& input, std::ostream& output) {
    string line;
    while (std::getline(input, line)) {
        if (trim(line).empty()) continue;
        const string text = answer(line);
        if (!text.empty()) output << text << '\n' << std::flush;
    }
}

string Server::answer(string_view message) {
    Value read;
    if (!query::parse_json(message, read)) {
        return query::error_response(Value(), query::kParseError, "The message is no JSON.");
    }
    if (read.kind() != Value::Kind::Array || read.elements().empty()) return answer_one(read);
    string all; // (several in one message: a version of the protocol had that)
    for (const Value& one : read.elements()) {
        const string text = answer_one(one);
        if (!text.empty()) all += (all.empty() ? "[" : ",") + text;
    }
    return all.empty() ? "" : all + "]";
}

string Server::answer_one(const Value& message) {
    const Value& id = message["id"];
    const string* method = message["method"].string();
    if (method == nullptr) {
        // (an answer: this server asks nothing)
        if (message.has("result") || message.has("error")) return "";
        return query::error_response(id, query::kInvalidRequest, "The message has no method.");
    }
    if (!message.has("id")) return ""; // (a notification)
    JsonWriter out;
    query::begin_response(out, id);
    const Value& params = message["params"];
    if (*method == "initialize") {
        initialize(out, params);
    } else if (*method == "ping") {
        out.begin_object();
        out.end_object();
    } else if (*method == "tools/list") {
        write_tools(out);
    } else if (*method == "tools/call") {
        const string name = agent::text_of(params["name"]);
        const Tool* tool = agent::tool_named(name);
        if (tool == nullptr && name != kOpen) {
            return query::error_response(id, query::kInvalidParams, "There is no tool " + name);
        }
        const Value& arguments = params["arguments"];
        write_answer(out, tool == nullptr ? open(arguments) : call(*tool, arguments));
    } else {
        return query::error_response(id, query::kMethodNotFound, "There is no method " + *method);
    }
    out.end_object();
    return out.take();
}

void Server::initialize(JsonWriter& out, const Value& params) const {
    const string asked = agent::text_of(params["protocolVersion"]);
    const bool is_known =
        std::find(std::begin(kVersions), std::end(kVersions), asked) != std::end(kVersions);
    out.begin_object();
    out.string("protocolVersion", is_known ? string_view(asked) : kVersions[0]);
    out.key("capabilities");
    out.begin_object();
    out.key("tools");
    out.begin_object();
    out.end_object();
    out.end_object();
    out.key("serverInfo");
    out.begin_object();
    out.string("name", "netlist-db");
    out.string("version", SPICE_VERSION);
    out.end_object();
    out.string("instructions",
               (open_.empty() ? "Open a netlist with circuit_open"
                              : "The netlist " + open_ +
                                    " is open. Open another one with "
                                    "circuit_open") +
                   ", or name its file in the argument netlist of a tool: several can be open at a "
                   "time. One that was changed is read again by itself.\n\n" +
                   string(agent::about_the_tools()));
    out.end_object();
}

Answer Server::open(const Value& arguments) {
    Given given;
    string fault;
    if (!given.read(open_arguments(), arguments, fault)) return {fault, true};
    agent::Reading how;
    how.file = agent::whole_path(folder_, *given.text("file"));
    if (const agent::Texts* sections = given.texts("sections")) {
        for (const string& text : *sections) {
            LibOverride section;
            if (!read_section(text, section)) {
                return {text + " is no section for another one: write tt=ss.", true};
            }
            how.sections.push_back(std::move(section));
        }
    }
    if (const agent::Texts* more = given.texts("more")) {
        for (const string& file : *more) {
            how.more.push_back(agent::whole_path(folder_, file));
            std::error_code failed;
            if (!std::filesystem::is_regular_file(how.more.back(), failed)) {
                return {"There is no file " + how.more.back() + ".", true};
            }
        }
    }
    const string* results = given.text("results");
    if (results != nullptr && !trim(*results).empty()) {
        how.listing = agent::whole_path(folder_, *results);
    }
    how.point = static_cast<std::size_t>(given.number("point", 0));
    if (given.has("has_title")) {
        how.title_line = given.yes("has_title") ? TitleLine::Yes : TitleLine::No;
    }
    if (!netlists_.open(how, fault)) return {fault, true};
    was_another_open_ = was_another_open_ || (!open_.empty() && open_ != how.file);
    open_ = how.file;
    Answer answer = netlists_.call(*agent::tool_named("circuit_overview"), open_, folder_, Value());
    if (!fault.empty()) answer.text = fault + "\n\n" + answer.text;
    return answer;
}

Answer Server::call(const Tool& tool, const Value& arguments) {
    const string named = agent::netlist_of(arguments, folder_);
    if (named.empty() && open_.empty()) {
        return {
            "No netlist is open. Open one with circuit_open, or name its file in the argument "
            "netlist.",
            true};
    }
    const string file = named.empty() ? open_ : named;
    Answer answer = netlists_.call(tool, file, folder_, arguments);
    if (open_.empty() && !answer.is_error) open_ = named;
    // (two agents can use one server, and each of them opens a netlist)
    if (named.empty() && was_another_open_) {
        answer.text = "(About " + file + ", which was opened last.)\n" + answer.text;
    }
    return answer;
}

} // namespace spice::mcp
