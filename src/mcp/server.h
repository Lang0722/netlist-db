// The MCP server of netlist-db: it offers the tools of an agent (src/agent) to each program that
// speaks the Model Context Protocol. What only it adds is the way to open a netlist.
#pragma once

#include <istream>
#include <ostream>
#include <string>
#include <string_view>

#include "agent/netlists.h"
#include "agent/tools.h"
#include "query/json.h"
#include "query/json_value.h"

namespace spice::mcp {

class Server {
  public:
    // `folder`: where the agent works; a file that it names counts from there. `file`: the netlist
    // that is open from the start; empty: none
    Server(std::string folder, std::string_view file);

    // The answer to a message, one line of JSON-RPC; empty: there is none
    std::string answer(std::string_view message);
    // The same for each line, until the input ends
    void run(std::istream& input, std::ostream& output);

  private:
    std::string answer_one(const query::Value& message);
    void initialize(query::JsonWriter& out, const query::Value& params) const;
    agent::Answer open(const query::Value& arguments);
    agent::Answer call(const agent::Tool& tool, const query::Value& arguments);

    const std::string folder_;
    agent::Netlists netlists_;
    std::string open_; // the netlist of a call that names none, with its whole path
    bool was_another_open_ = false;
};

} // namespace spice::mcp
