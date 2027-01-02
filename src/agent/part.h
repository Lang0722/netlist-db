// A part of a level: some elements and nets of it, which a person has selected or an agent asks
// for. It is a circuit of its own: which nets are only between them, and which lead to the rest.
#pragma once

#include <cstddef>
#include <string>

#include "agent/bench.h"
#include "agent/words.h"

namespace spice::agent {

struct Selection {
    Texts elements, nets; // by their names in the level
    bool is_empty() const { return elements.empty() && nets.empty(); }
};
// Which of these names are elements of the level `path`, and which ones nets
bool split(Bench& bench, const std::string& path, const Texts& names, Selection& selection,
           std::string& fault);

// The part as `circuit_level` tells it, its elements from the `first` one on. `is_of_person`: they
// have selected it
bool part_text(Bench& bench, const std::string& path, const Selection& selection, std::size_t first,
               bool is_of_person, std::string& text);
// The same in short, for a message of the person
bool selected_text(Bench& bench, const std::string& path, const Selection& selection,
                   std::string& text);

} // namespace spice::agent
