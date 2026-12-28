// The statements of a text as the parser reads them, by the lines where they
// are written: each with its `+` lines and the lines that a `\` joins, its dot
// command, and the block it opens or closes. The folds and the split of a
// file are made of them, so they follow the parser's rules without a parse:
// the scanner's lines and the block rules of the parser.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace spice::language {

// A run of statements that one statement opens and a later one closes
enum class Block {
    None,
    Subckt, // `.subckt` ... `.ends`, `.macro` ... `.eom`
    Lib,    // `.lib <section>` ... `.endl`
    If,     // `.if` ... `.endif`
    Data,   // `.data` ... `.enddata`: its rows are no statements
    Prot,   // `.prot` ... `.unprot`: encrypted lines (`.prot freelib`) are no statements
    Alter,  // `.alter` ... the next one, or `.end`: only the folds have it
};

// Lines are counted from 0.
struct Statement {
    std::uint32_t lead = 0;  // the first of the blank and comment lines right before it
    std::uint32_t first = 0; // its first line
    std::uint32_t last = 0;  // its last line: a `+` line, or a line that a `\` joins
    std::string command;     // its dot command by its full name, in lower case; or empty
    Block opens = Block::None;
    Block closes = Block::None;
};

struct TextStatements {
    std::vector<Statement> statements;
    // The comment lines, also those between the `+` lines of a statement,
    // but not those of the rows of a block
    std::vector<std::uint32_t> comments;
    // The last line with text, or with a line break (0 for an empty text)
    std::uint32_t last_line = 0;
};

// The statements of `text`, a file as it is written. The text is decoded as
// the parser decodes it: lone CRs end lines, `//` starts a comment.
TextStatements read_statements(std::string text);

} // namespace spice::language
