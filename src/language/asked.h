// What the word at a place of a deck asks for: what the parser read it as
// (the sites of the tables), else what the line around it makes of it.
#pragma once

#include <cstddef>
#include <cstdint>

#include "language/reader.h"
#include "editor/tables.h"
#include "spice/text.h"

namespace spice::language {

struct Asked {
    enum class Kind {
        Include,      // an include line: `target` is the file it reads, or editor::kNone
        Element,      // the name of an element, or a key of one that is no X line
        Node,         // a node of a line, or the argument of an output variable
        Pin,          // the node number `pin` of an X line
        Callee,       // the subckt name of an X line
        CalleeParam,  // a key of an X line: a parameter of its subckt
        Model,        // the model name of a device line
        ModelOrValue, // a word after the nodes of an R, C or L line
        Value,        // a name in an expression: a parameter or a function
        Argument,     // an argument of a `.param` function, named in its header at `argument`
        Definition,   // the name of the definition `target`, where it is defined
        Subckt,       // the name of a subckt that a command writes (`.ends inv`)
        Any,          // a word of an element line that the parser did not read
    };
    Kind kind = Kind::Element;
    std::uint32_t file = 0;
    Span word;                         // the word at the place
    std::uint32_t level = editor::kNone;  // the level of the line
    std::uint32_t target = editor::kNone; // Include, Definition
    std::uint32_t pin = 0;             // Pin
    Span argument;                     // Argument
    Span element;                      // the name of the element of the line, when known
    Span callee;                       // the subckt name of an X line
};

// A byte of a name that an expression can hold, as src/eval/expr.cc reads it
// (a byte of a UTF-8 character that is not ASCII is one too)
bool in_plain_name(char c);

// What the word at byte `offset` of `file` asks for. False where nothing is
// asked: a comment, the title line, a dot command, a word that names nothing
// (a key of a `.model` card), no word.
bool asked_at(Reader& reader, std::uint32_t file, std::size_t offset, Asked& asked);

} // namespace spice::language
