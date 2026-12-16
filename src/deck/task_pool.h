// A small pool of threads that run tasks; a task can add tasks. The thread
// that calls `wait` runs tasks too, so a pool of one thread starts none
// (`ParseOptions::threads = 1` makes the loader easy to debug).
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
    // `threads`: at least 1, the one that calls `wait` included
    explicit TaskPool(unsigned threads);
    ~TaskPool();
    TaskPool(const TaskPool&) = delete;
    TaskPool& operator=(const TaskPool&) = delete;

    void run(std::function<void()> task);

    // Runs tasks until none is left and none is running
    void wait();

  private:
    // Until no task is left or running when `stop_when_idle` (`wait`), else
    // until the pool is destroyed (a worker)
    void work(bool stop_when_idle);

    std::mutex mutex_;
    std::condition_variable changed_; // a task was added, or the last one ended
    std::deque<std::function<void()>> tasks_;
    unsigned running_ = 0; // tasks that are running now
    bool closing_ = false;
    std::vector<std::thread> workers_;
};

} // namespace spice
