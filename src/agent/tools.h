// The tools: what an agent can ask about a netlist. They are defined here once, each with its name,
// what it is for, and its arguments. The MCP server (src/mcp) and the workbench offer these, and
// each adds what only it can do.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "agent/bench.h"
#include "agent/words.h"
#include "query/json.h"
#include "query/json_value.h"

namespace spice::agent {

struct Argument {
    enum class Kind { Text, Texts, Number, Yes };
    // A file that it names is read or written: a program can ask the person first
    enum class File { None, Read, Written };

    const char* name = "";
    Kind kind = Kind::Text;
    const char* about = "";
    bool is_needed = false;
    File file = File::None;
};

class Given;

struct Tool {
    const char* name;
    const char* about;
    std::vector<Argument> arguments;
    // False: `text` says what is wrong
    bool (*run)(Bench& bench, const Given& given, std::string& text);

    bool writes() const;
};

// The arguments of a call
class Given {
  public:
    // False: one is missing, another one is not known, or it is no value for it; `fault`
    bool read(const std::vector<Argument>& all, const Value& arguments, std::string& fault);

    bool has(std::string_view name) const { return find(name) != nullptr; }
    const std::string* text(std::string_view name) const; // null: not given
    const Texts* texts(std::string_view name) const;
    std::uint64_t number(std::string_view name, std::uint64_t otherwise) const; // from 1 on
    bool yes(std::string_view name) const;

  private:
    struct One {
        std::string_view name;
        Texts texts; // of a text one
        std::uint64_t number = 0;
        bool is_yes = false;
    };
    const One* find(std::string_view name) const;

    std::vector<One> all_;
};

// Each can be asked about another netlist than the open one: the argument `netlist` names its file
const std::vector<Tool>& tools();
const Tool* tool_named(std::string_view name); // null: there is none
// That file, with its whole path; empty: the call is about the open one
std::string netlist_of(const Value& arguments, const std::string& folder);

// What an agent is told before it asks: how a netlist is read by its connections, and how things
// are named
std::string_view about_the_tools();

// The JSON Schema of an object with these arguments
void write_schema(query::JsonWriter& out, const std::vector<Argument>& arguments);

// The answer of a tool about the netlist on the bench
struct Answer {
    std::string text;
    bool is_error = false;
};
Answer call(const Tool& tool, Bench& bench, const Value& arguments);

} // namespace spice::agent
