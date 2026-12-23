// The blocks that the parser keeps as text and does not read, because their lines
// are no element lines: `.variation` ... `.end_variation` and
// `.design_exploration` ... `.end_design_exploration` of HSPICE, and `.control`
// ... `.endc` of ngspice.
#pragma once

#include <string>
#include <string_view>

#include "scan/cursor.h"

namespace spice {

// Whether `command` (as `command_of` gives it) opens such a block
bool opens_unread_block(std::string_view command);

// The command that closes the block of `command`: `end_variation`, `endc`
std::string closing_command(std::string_view command);

// From after the keyword of `command`: `next` is after the closing line (any
// letter case) and its `+` lines. False when no later line closes it: `next` is
// then the end of the text. The lines between are not read, so their text can be
// anything, the lines of the inner blocks (`.global_variation` ...
// `.end_global_variation`) included.
bool find_block_end(const Cursor& c, std::string_view command, Cursor& next);

// Whether HSPICE ignores each line of the block from `c` to `next`, as `find_block_end` takes
// and gives them: comments, and lines with one word (decks `control_*` of
// scripts/hspice_kit/choices)
bool has_lone_words_only(const Cursor& c, const Cursor& next);

} // namespace spice
