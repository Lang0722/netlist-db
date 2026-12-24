// The answer `hints`: what an editor shows in the text of some lines of a
// document, between its words. Before a node of an X line, the name of the
// port it connects (pin_names.h). After a value written as an expression,
// what it evaluates to (`= 1.5k`), where it is one value: at the top level,
// and in a subckt that the decks instantiate once.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "editor/places.h"
#include "language/answers.h"

namespace spice::language {

struct Hint {
    enum class Kind { Value, PinName };
    Kind kind = Kind::Value;
    std::uint32_t file = 0;
    std::size_t offset = 0; // the end of the value, the start of the node
    std::string label;
};

struct Hints {
    std::optional<Waits> waits;
    std::vector<Hint> hints;
};

// From `from` to `to` (places as written) of the document of `places[0]`:
// the place of the document in each deck that holds it (a file of it, any
// offset), its own deck first. `values` and `pins` choose the kinds; each
// kind has at most kMaxHints.
Hints hints(const std::vector<Place>& places, editor::TextPlace from, editor::TextPlace to,
            bool values, bool pins, bool wait);

} // namespace spice::language
