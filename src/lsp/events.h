// What the loop of a session reads, from the threads that read the editor,
// parse and evaluate: one queue.
#pragma once

#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <utility>

#include "lsp/deck.h"
#include "lsp/evaluations.h"
#include "query/json_value.h"

namespace spice::lsp {

using query::Value;

struct Event {
    enum class Kind {
        Message,  // a message of the editor
        Loaded,   // an evaluation that a thread finished
        Parsed,   // the deck of the document `deck.root`, which a thread parsed
        InputEnd, // the input ended
    };
    Kind kind = Kind::InputEnd;
    Value message;
    EvalKey loaded;
    Deck deck;
};

class Events {
  public:
    using Clock = std::chrono::steady_clock;

    void push(Event event) {
        {
            std::lock_guard<std::mutex> held(lock_);
            events_.push_back(std::move(event));
        }
        arrived_.notify_one();
    }

    // The next event, waiting for it
    Event pop() {
        std::unique_lock<std::mutex> held(lock_);
        arrived_.wait(held, [&] { return !events_.empty(); });
        return take();
    }

    // The next event; false when none arrived before `deadline`
    bool pop_until(Clock::time_point deadline, Event& event) {
        std::unique_lock<std::mutex> held(lock_);
        if (!arrived_.wait_until(held, deadline, [&] { return !events_.empty(); })) return false;
        event = take();
        return true;
    }

  private:
    Event take() {
        Event event = std::move(events_.front());
        events_.pop_front();
        return event;
    }

    std::mutex lock_;
    std::condition_variable arrived_;
    std::deque<Event> events_;
};

} // namespace spice::lsp
