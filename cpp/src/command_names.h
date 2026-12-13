// The names of dot commands: the short forms that HSPICE reads, and the
// commands that it knows.
#pragma once

#include <string>
#include <string_view>

namespace spice {

// The command that `cmd`, a dot command in lower case without its dot,
// stands for: `inc` is `include`, `sub` is `subckt`. A word that is no
// short form is returned as it is.
//
// The result can be `cmd` itself, so `cmd` must live as long as the result
// is used: a temporary string is refused.
std::string_view canonical_command(std::string_view cmd);
std::string_view canonical_command(std::string&&) = delete;

// Whether `cmd` (in lower case) is a command of HSPICE that the parser
// keeps as written without a warning (`tran`, `print`, `meas`, ...).
bool is_known_command(std::string_view cmd);

} // namespace spice
