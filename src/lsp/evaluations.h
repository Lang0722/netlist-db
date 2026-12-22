// The evaluations of the decks of a session: the hierarchy facts of a deck,
// or the session of its parse with a subckt as its root. The engine keeps each
// one with its deck; here each runs once at a time, on a thread of its own. The
// session never waits for one: it asks again when it is done.
#pragma once

#include <exception>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <utility>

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
    // Starts the evaluation `key` of `deck`, unless it runs or failed (the same
    // deck would fail again). `done` is called on its thread when it is there.
    void start(const EvalKey& key, std::shared_ptr<const language::LanguageDeck> deck,
               std::function<void()> done);

    // The evaluation `key` is there. The deck can drop it later, and `start`
    // then starts it again.
    void ended(const EvalKey& key) { started_.erase({key.root, key.top}); }

    // Forgets the evaluations of the deck `root`, which is replaced or closed.
    void forget(const std::string& root);

  private:
    std::set<std::pair<std::string, std::string>> started_;
};

// Tells on standard error that `what` failed with `error`: an answer, a parse
// or an evaluation of the server, which goes on without it
void report_failure(const std::string& what, const std::exception& error);

} // namespace spice::lsp
