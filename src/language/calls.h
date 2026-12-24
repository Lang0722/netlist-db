// The answers of the call hierarchy: the subckts that a cell (a subckt, or
// the top level of a file) instantiates with its X lines, and the cells that
// instantiate it. An X line instantiates the subckts that the hierarchy
// facts bind it to, else the subckt it calls in the contexts of its level.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "language/answers.h"

namespace spice::language {

// What an entry of the call tree stands for
enum class Stands {
    TopLevel, // the statements of a file that are in no subckt
    Subckt,
    Line,    // an X line: below it what its subckt instantiates, above it its cell
    Nothing, // a name that no subckt has, or the count of the entries left out
};

// What an entry stands for, as the protocol data of an entry names it: `top`,
// `subckt`, `line`, `none`
const char* stands_name(Stands stands);
Stands stands_of(std::string_view name);

// An entry: `range` is its whole text and `selection` its name, in `file`
struct CallItem {
    Stands stands = Stands::Nothing;
    std::string name;
    // The ports of a subckt, `top level`; by cell, the number of X lines
    // (`×3`); of an X line, the subckt it calls or the cell that holds it
    std::string detail;
    std::uint32_t file = 0;
    Span range;
    Span selection;
};

// The X lines between a cell and another one
struct Call {
    CallItem item; // the other cell, or the X line
    // Where the X lines are, in the file of the entry that holds them: by
    // cell, their subckt names (at most kMaxLines); by line, its name
    std::vector<Span> lines;
};

// How the X lines of an answer are listed
enum class Listing {
    ByCell, // one entry for each cell, with the number of the lines (`inv ×2`)
    ByLine, // one entry for each line (`x1 inv`)
};

struct CallItemAnswer {
    std::optional<Waits> waits;
    bool found = false;
    const LanguageDeck* deck = nullptr; // that has the entry
    CallItem item;
};

// The entry for a place: the subckt that the word there names (on an X
// line, a `.subckt` or an `.ends` line), else the cell that holds the place;
// of the first place that has one
CallItemAnswer call_item(const std::vector<Place>& places, bool wait);

struct Calls {
    std::optional<Waits> waits;
    bool known = false; // the text still has the entry
    std::vector<Call> calls;
};

// The calls of the entry at `place` that stands for `stands`: what it
// instantiates (`outgoing`), else what instantiates it
Calls calls(const Place& place, Stands stands, bool outgoing, Listing listing, bool wait);

} // namespace spice::language
