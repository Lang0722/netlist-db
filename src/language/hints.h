// The answers `pin hints` and `value hints`: what an editor shows in the text
// of some lines of a document, between its words.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "editor/places.h"
#include "language/answers.h"

namespace spice::language {

// The most hints that one answer gives
constexpr std::size_t kMaxHints = 400;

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

// Both are from `from` to `to` (places as written) of a document, given by any
// place of it.

// Before each node of an X line, the name of the port it connects (`a:`), so
// that a line of many nodes reads without its `.subckt` line. A node with the
// name of its port has none, and a node of a line that connects no subckt.
Hints pin_hints(const Place& document, editor::TextPlace from, editor::TextPlace to, bool wait);

// After a value written as an expression, what it evaluates to (`= 1.5k`),
// where it is one value: at the top level, and in a subckt that the decks
// instantiate once. `documents`: the document in each deck that holds it, its
// own deck first.
Hints value_hints(const std::vector<Place>& documents, editor::TextPlace from,
                  editor::TextPlace to, bool wait);

} // namespace spice::language
