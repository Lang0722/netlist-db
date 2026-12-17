// The places of a question about a document, with their decks locked and
// their facts taken for the answer. The places are the document in each deck
// that holds it, the document's own deck first.
#pragma once

#include <cstddef>
#include <mutex>
#include <vector>

#include "editor/places.h"
#include "language/answers.h"

namespace spice::language {

class Question {
  public:
    // At the places as given
    explicit Question(std::vector<Place> places);

    // At the place as written `at` of the document, in each deck that holds
    // it: none when its own deck does not. `own_first`: in the order given,
    // else with the own deck last (a deck that reads the document from
    // another one has what the document does not define).
    Question(std::vector<Place> documents, editor::TextPlace at, bool own_first);

    const std::vector<Place>& places() const { return places_; }
    // The given place of place `k`
    std::size_t deck(std::size_t k) const { return decks_[k]; }

  private:
    std::vector<Place> places_;
    std::vector<std::size_t> decks_;
    std::vector<std::unique_lock<std::mutex>> locks_;
};

} // namespace spice::language
