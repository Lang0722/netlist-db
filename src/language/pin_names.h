// The answer `pin names`: before each node of an X line in some lines of a
// document, the name of the port it connects (`a:`), so that a line of many
// nodes reads without its `.subckt` line. A node with the name of its port
// gets none, and a node of a line that connects no subckt has none.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "editor/places.h"
#include "language/answers.h"

namespace spice::language {

// The most names that one answer gives
constexpr std::size_t kMaxHints = 400;

struct PinName {
    std::uint32_t file = 0;
    std::size_t offset = 0; // of the node
    std::string label;
};

struct PinNames {
    std::optional<Waits> waits;
    std::vector<PinName> names;
};

// In the document of `place`, from `from` to `to` (places as written)
PinNames pin_names(const Place& place, editor::TextPlace from, editor::TextPlace to, bool wait);

} // namespace spice::language
