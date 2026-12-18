// An evaluation on a thread of its own.
#include "lsp/evaluations.h"

#include <cstdio>
#include <thread>
#include <utility>

namespace spice::lsp {

void Evaluations::start(const EvalKey& key, std::uint64_t revision,
                        std::shared_ptr<const language::LanguageDeck> deck,
                        std::function<void()> done) {
    if (!started_.emplace(key.root, key.top, revision).second) return;
    std::thread([deck = std::move(deck), top = key.top, done = std::move(done)] {
        // (one that fails leaves the deck without it: a request then answers
        // without it when its time is over)
        try {
            if (top.empty()) {
                deck->evaluate();
            } else {
                deck->evaluate_as_top(top);
            }
        } catch (const std::exception& error) {
            report_failure(top.empty() ? "an evaluation" : "the evaluation of " + top, error);
        }
        done();
    }).detach();
}

void report_failure(const std::string& what, const std::exception& error) {
    // (the threads of the server report at once: one call of C stdio, which
    // locks the stream, writes the line whole; `std::cerr` would also flush
    // `std::cout`, which only the loop writes)
    std::string line = "netlist-lsp: " + what + " failed: " + error.what() + "\n";
    std::fputs(line.c_str(), stderr);
}

void Evaluations::forget(const std::string& root) {
    for (auto started = started_.begin(); started != started_.end();) {
        started = std::get<0>(*started) == root ? started_.erase(started) : std::next(started);
    }
}

} // namespace spice::lsp
