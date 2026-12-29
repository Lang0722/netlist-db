// The encrypted text in a netlist, which only HSPICE can read. Its program
// `metaencrypt` writes it in two forms: as lines between `.prot` and `.unprot`,
// where a word after `.prot` names the encryption, and, with a key, as a whole
// file that is no text.
#pragma once

#include <string>
#include <string_view>

namespace spice {

// Whether `word`, the one after `.prot`, names an encryption (`freelib`,
// `custom`, `ddl1`, `ddl2`): the lines below are encrypted then
bool names_encryption(std::string_view word);

// Turns the encrypted lines into blanks, so all others keep their places. They
// go up to the `.unprot` line. `metaencrypt` encrypts that line too: then they
// go up to the next command (`.ends`, `.endl`, ...) or the end of the text.
void blank_encrypted_lines(std::string& text);

// Whether the bytes of a file are no text
bool is_binary(std::string_view bytes);

} // namespace spice
