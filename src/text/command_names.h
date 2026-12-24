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

// The command that `written`, a dot command in any letter case without
// its dot, stands for, in lower case: `INC` is `include`.
std::string command_of(std::string_view written);

// Whether `cmd` (in lower case) is a command of HSPICE that the parser has no
// reader for, and keeps as written (`fft`, `noise`, `save`, ...).
bool is_known_command(std::string_view cmd);

} // namespace spice
