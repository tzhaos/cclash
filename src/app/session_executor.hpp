#pragma once

#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>

#include "cclash/infra/task_runner.hpp"

namespace cclash::app {

// User actions, IPC and monitors share one FIFO. A command and its commit run
// on the same worker. Queued operations never start after shutdown.
class SessionExecutor {
    using Command = infra::TaskRunner::Task;
    std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<Command> pending_;
    bool closing_ = false;
    std::jthread worker_{[this] {
        for (;;) {
            Command command;
            {
                std::unique_lock lock(mutex_);
                ready_.wait(lock, [&] { return closing_ || !pending_.empty(); });
                if (closing_) return;
                command = std::move(pending_.front());
                pending_.pop_front();
            }
            command();
        }
    }};

public:
    ~SessionExecutor() { stop(); }

    void post(Command command) {
        {
            std::lock_guard lock(mutex_);
            if (closing_) return;
            pending_.push_back(std::move(command));
        }
        ready_.notify_one();
    }

    void stop() {
        {
            std::lock_guard lock(mutex_);
            if (closing_) return;
            closing_ = true;
            pending_.clear();
        }
        ready_.notify_one();
        worker_.join();
    }
};

} // namespace cclash::app
