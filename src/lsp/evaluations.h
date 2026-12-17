// The evaluations of the decks of a session: the hierarchy facts of a deck,
// or the session of its parse with a subckt as its root. The engine keeps each
// one with its deck; here each is started once, on a thread of its own. The
// session never waits for one: it asks again when it is done.
#pragma once

#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <tuple>

#include "language/deck.h"

namespace spice::lsp {

// One evaluation of the deck of the open document `root`: its facts, or the
// session with the subckt `top` as its top cell
struct EvalKey {
    std::string root;
    std::string top; // empty: the facts

    bool operator==(const EvalKey& other) const {
        return root == other.root && top == other.top;
    }
};

class Evaluations {
  public:
    // Starts the evaluation `key` of `deck`, the deck of `revision`, unless it
    // was started. `done` is called on the thread of the evaluation when it
    // ends.
    void start(const EvalKey& key, std::uint64_t revision,
               std::shared_ptr<const language::LanguageDeck> deck, std::function<void()> done);

    // Forgets the evaluations of the deck `root`, which is replaced or closed.
    void forget(const std::string& root);

  private:
    std::set<std::tuple<std::string, std::string, std::uint64_t>> started_;
};

// Tells on standard error that `what` failed with `error`: an answer, a parse
// or an evaluation of the server, which goes on without it
void report_failure(const std::string& what, const std::exception& error);

} // namespace spice::lsp
