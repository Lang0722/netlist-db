// An evaluation on a thread of its own.
#include "lsp/evaluations.h"

#include <thread>
#include <utility>

namespace spice::lsp {

void Evaluations::start(const EvalKey& key, std::uint64_t revision,
                        std::shared_ptr<const language::LanguageDeck> deck,
                        std::function<void()> done) {
    if (!started_.emplace(key.root, key.top, revision).second) return;
    std::thread([deck = std::move(deck), top = key.top, done = std::move(done)] {
        if (top.empty()) {
            deck->evaluate();
        } else {
            deck->evaluate_as_top(top);
        }
        done();
    }).detach();
}

void Evaluations::forget(const std::string& root) {
    for (auto started = started_.begin(); started != started_.end();) {
        started = std::get<0>(*started) == root ? started_.erase(started) : std::next(started);
    }
}

} // namespace spice::lsp
