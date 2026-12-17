// The places of a question, its decks locked in the order of their addresses.
#include "language/question.h"

#include <algorithm>
#include <utility>

#include "language/deck.h"
#include "language/reader.h"

namespace spice::language {

Question::Question(std::vector<Place> places) : places_(std::move(places)) {
    std::vector<const LanguageDeck*> decks;
    for (std::size_t k = 0; k < places_.size(); ++k) {
        decks_.push_back(k);
        decks.push_back(places_[k].deck);
    }
    std::sort(decks.begin(), decks.end());
    decks.erase(std::unique(decks.begin(), decks.end()), decks.end());
    for (const LanguageDeck* deck : decks) {
        locks_.emplace_back(deck->lock());
        deck->reader().begin_answer();
    }
}

Question::Question(std::vector<Place> documents, editor::TextPlace at, bool own_first)
    : Question(std::move(documents)) {
    std::vector<Place> located;
    std::vector<std::size_t> decks;
    for (std::size_t k = 0; k < places_.size(); ++k) {
        Place place;
        if (!locate(places_[k], at, place)) {
            if (k == 0) break;
            continue;
        }
        located.push_back(place);
        decks.push_back(k);
    }
    if (!own_first && !located.empty()) {
        std::rotate(located.begin(), located.begin() + 1, located.end());
        std::rotate(decks.begin(), decks.begin() + 1, decks.end());
    }
    places_ = std::move(located);
    decks_ = std::move(decks);
}

} // namespace spice::language
