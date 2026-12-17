// The answers of the language server about names, as plain values: where a
// name is defined, where it is used, the calls between the cells and the
// nets through them. An answer reads a place in the decks of the open
// documents that hold it, the deck of its own document first: a file opened
// for itself finds the names of a deck that reads it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "editor/places.h"
#include "language/asked.h"
#include "language/reader.h"

namespace spice::language {

// The most cells that a list of calls gives; the rest are counted in a last
// entry
constexpr std::size_t kMaxCalls = 2000;
// The most X lines that a list of calls gives for one cell
constexpr std::size_t kMaxLines = 1000;
// The most steps of a net that one answer gives; the rest are counted
constexpr std::size_t kMaxHops = 2000;
// The most places of a net with what is below it
constexpr std::size_t kMaxPlaces = 20000;
// The most nets below a net that its places are read in
constexpr std::size_t kMaxNets = 2000;
// The most text that the uses of a parameter are searched in
constexpr std::size_t kMaxSearchBytes = std::size_t{64} << 20;

// A place in the deck of an open document: a file of the deck and a byte of
// its text
struct Place {
    const LanguageDeck* deck = nullptr;
    std::uint32_t file = 0;
    std::size_t offset = 0;
};

// A text that an answer gives: in the deck of the place `deck` of the
// question
struct Found {
    std::size_t deck = 0;
    std::uint32_t file = 0;
    Span span;
};

// An answer that needs the hierarchy facts of a deck that are not computed
// yet: the place whose deck it is. With `top`: the session of that deck with
// the subckt `top` as its root (LanguageDeck::evaluate_as_top).
struct Waits {
    bool waits = false;
    std::size_t deck = 0;
    std::string top;
};

// Whether an answer that reads the contexts of `level` of `place` waits for
// its facts (`wait`: it can wait)
bool waits_for_facts(const Place& place, std::uint32_t level, bool wait);
// Whether an answer that reads every level of the deck of `place` waits
bool waits_for_deck(const Place& place, bool wait);

// The files of the deck of `place` that are of its document: the whole file
// and its sections
std::vector<std::uint32_t> files_of_document(const Place& place);

// The place of the written place `at` of the document of `document` in its
// deck: in the `.lib` section that holds the line, else in the whole file.
// False for a line that no file of the document covers.
bool locate(const Place& document, editor::TextPlace at, Place& found);

} // namespace spice::language
