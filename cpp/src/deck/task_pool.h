// A small pool of threads that run tasks.
//
//     TaskPool pool(4);
//     pool.run([] { ... });      // a task can call `run` too
//     pool.wait();               // until every task is done
//
// The thread that calls `wait` runs tasks too. So a pool of one thread
// starts no thread at all: every task runs inside `wait`, one after the
// other, which is the easy way to debug the loader (`ParseOptions::threads
// = 1`).
#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace spice {

class TaskPool {
  public:
    // `threads`: how many threads run tasks, with the one that calls
    // `wait`. At least 1.
    explicit TaskPool(unsigned threads);
    ~TaskPool();
    TaskPool(const TaskPool&) = delete;
    TaskPool& operator=(const TaskPool&) = delete;

    // Adds a task. It runs on any thread of the pool.
    void run(std::function<void()> task);

    // Runs tasks until none is left and none is running.
    void wait();

  private:
    // Runs tasks until `stop_when_idle` holds and no task is left or
    // running (`wait`), or until the pool is destroyed (a worker).
    void work(bool stop_when_idle);

    std::mutex mutex_;
    std::condition_variable changed_; // a task was added, or the last one ended
    std::deque<std::function<void()>> tasks_;
    unsigned running_ = 0; // tasks that are running now
    bool closing_ = false;
    std::vector<std::thread> workers_;
};

} // namespace spice
