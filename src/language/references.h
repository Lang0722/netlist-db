// The answer `references`: the places that name what the word at a place
// names. They are the inverse of `definition`: the words that can name it
// (by their text) whose definition, read in their contexts, is it. A port
// and a net have their nodes in their cell, the pins of the X lines that
// connect the port, and the nets below them.
#pragma once

#include <vector>

#include "language/answers.h"
#include "language/nets.h"

namespace spice::language {

struct References {
    Waits waits;
    std::vector<Found> declarations;
    std::vector<Found> uses;
};

// In the deck of each place
References references(const std::vector<Place>& places, bool wait);

// The declarations of `found` (when `declarations`) and its uses, each place
// once: two decks of `places` that hold one file give its places twice, and
// the uses of the cards of the bins of a model are one use.
std::vector<Found> distinct_places(const References& found, const std::vector<Place>& places,
                                   bool declarations);

// The words of `files` (null: every file) whose definition is `target`
std::vector<FilePlace> uses_of(Reader& reader, const Target& target,
                               const std::vector<std::uint32_t>* files);

// The net that the word at a place names, and whether it is the port
// `port` of its subckt
struct NetAt {
    Net net;
    Span word;
    std::string name;
    bool is_port = false;
    Target port;
};
bool net_named(Reader& reader, std::uint32_t file, std::size_t offset, NetAt& found);

} // namespace spice::language
