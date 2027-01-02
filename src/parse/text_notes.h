// What is said of the text of a file, before its statements count: bytes, line
// ends and comments that HSPICE reads in another way, and a text that only
// HSPICE can read. One diagnostic for each, at the first line that has it.
#pragma once

#include "spice/tree.h"

namespace spice {

// Bytes that are not UTF-8, and lines that a lone CR ends
void note_bytes(SourceFile& file);

// `;` comments, in the lines that HSPICE reads: after the parse, which finds
// the title line and the `.end` line
void note_comments(SourceFile& file);

// A file that is no text. It is one block of lines that nobody here can read
void note_encrypted(SourceFile& file);

} // namespace spice
