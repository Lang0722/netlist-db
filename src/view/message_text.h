// A message of the loader as a title and a text for the list of checks. In a message names stand in
// backticks, its place comes first, and the line of the netlist last: ``M3 in subckt `a`: `m=0` is
// a multiplier of zero or less (first at `X1.M3`). Line: `M3 …```
#pragma once

#include <string>
#include <string_view>

namespace spice::view {

struct MessageText {
    std::string title, text;
};

// The title is what the message says first, about `element` or about what it names itself, and the
// text is the rest. Without a title, because that is too long for one, the text is all of it
MessageText message_text(const std::string& message, const std::string& element);
// All of it, without the backticks and the line of the netlist
std::string plain_message(const std::string& message);

} // namespace spice::view
