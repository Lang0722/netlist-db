#include "deck/task_pool.h"

#include <utility>

namespace spice {

TaskPool::TaskPool(unsigned threads) {
    for (unsigned k = 1; k < threads; ++k) {
        workers_.emplace_back([this] { work(false); });
    }
}

TaskPool::~TaskPool() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        closing_ = true;
    }
    changed_.notify_all();
    for (std::thread& worker : workers_) worker.join();
}

void TaskPool::run(std::function<void()> task) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        tasks_.push_back(std::move(task));
    }
    changed_.notify_one();
}

void TaskPool::wait() { work(true); }

void TaskPool::work(bool stop_when_idle) {
    std::unique_lock<std::mutex> lock(mutex_);
    for (;;) {
        if (!tasks_.empty()) {
            std::function<void()> task = std::move(tasks_.front());
            tasks_.pop_front();
            ++running_;
            lock.unlock();
            task();
            lock.lock();
            --running_;
            // the last task ended: `wait` can return
            if (tasks_.empty() && running_ == 0) changed_.notify_all();
            continue;
        }
        if (closing_) return;
        if (stop_when_idle && running_ == 0) return;
        changed_.wait(lock);
    }
}

} // namespace spice
