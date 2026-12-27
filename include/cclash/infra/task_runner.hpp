#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <semaphore>
#include <stop_token>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#if __has_include(<moodycamel/concurrentqueue.h>)
#include <moodycamel/concurrentqueue.h>
#elif __has_include(<concurrentqueue/moodycamel/concurrentqueue.h>)
#include <concurrentqueue/moodycamel/concurrentqueue.h>
#else
#include <concurrentqueue.h>
#endif

namespace cclash::infra {

// Fixed-capacity, zero-allocation O(1) wrap-around ring buffer for live streams.
template <typename T, std::size_t Capacity>
class RingBuffer {
    static_assert(Capacity > 0, "RingBuffer capacity must be > 0");

public:
    static constexpr std::size_t capacity() noexcept { return Capacity; }

    void push(T value) {
        data_[head_] = std::move(value);
        head_ = (head_ + 1) % Capacity;
        if (count_ < Capacity) {
            ++count_;
        }
    }

    template <typename... Args>
    void emplace(Args&&... args) {
        data_[head_] = T(std::forward<Args>(args)...);
        head_ = (head_ + 1) % Capacity;
        if (count_ < Capacity) {
            ++count_;
        }
    }

    void clear() noexcept {
        head_ = 0;
        count_ = 0;
    }

    [[nodiscard]] std::size_t size() const noexcept { return count_; }
    [[nodiscard]] bool empty() const noexcept { return count_ == 0; }

    [[nodiscard]] const T& operator[](std::size_t idx) const noexcept {
        const std::size_t start = (count_ == Capacity) ? head_ : 0;
        return data_[(start + idx) % Capacity];
    }

    [[nodiscard]] T& operator[](std::size_t idx) noexcept {
        const std::size_t start = (count_ == Capacity) ? head_ : 0;
        return data_[(start + idx) % Capacity];
    }

    [[nodiscard]] const T& back() const noexcept {
        return (*this)[count_ - 1];
    }

    [[nodiscard]] std::vector<T> to_vector() const {
        std::vector<T> out;
        out.reserve(count_);
        for (std::size_t i = 0; i < count_; ++i) {
            out.push_back((*this)[i]);
        }
        return out;
    }

private:
    std::array<T, Capacity> data_{};
    std::size_t head_ = 0;
    std::size_t count_ = 0;
};

// Lock-free MPMC async task executor backed by moodycamel::ConcurrentQueue + counting_semaphore + jthread.
class TaskRunner {
public:
#if defined(__cpp_lib_move_only_function) && __cpp_lib_move_only_function >= 202110L
    using Task = std::move_only_function<void()>;
#else
    class Task {
    public:
        Task() noexcept = default;
        Task(std::nullptr_t) noexcept {}
        Task(Task&&) noexcept = default;
        Task& operator=(Task&&) noexcept = default;
        Task(const Task&) = delete;
        Task& operator=(const Task&) = delete;

        template <typename F>
            requires(!std::same_as<std::decay_t<F>, Task> && std::invocable<std::decay_t<F>&>)
        Task(F&& fn) : impl_(std::make_unique<Model<std::decay_t<F>>>(std::forward<F>(fn))) {}

        explicit operator bool() const noexcept { return impl_ != nullptr; }
        void operator()() {
            if (impl_) impl_->invoke();
        }

    private:
        struct Concept {
            virtual ~Concept() = default;
            virtual void invoke() = 0;
        };
        template <typename F>
        struct Model final : Concept {
            F fn;
            explicit Model(F&& f) : fn(std::move(f)) {}
            explicit Model(const F& f) : fn(f) {}
            void invoke() override { fn(); }
        };
        std::unique_ptr<Concept> impl_;
    };
#endif

    explicit TaskRunner(std::size_t worker_count = 4) {
        const std::size_t n = std::max<std::size_t>(1, worker_count);
        workers_.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            workers_.emplace_back([this](std::stop_token st) { worker_loop(std::move(st)); });
        }
    }

    ~TaskRunner() { stop(); }

    TaskRunner(const TaskRunner&) = delete;
    TaskRunner& operator=(const TaskRunner&) = delete;
    TaskRunner(TaskRunner&&) = delete;
    TaskRunner& operator=(TaskRunner&&) = delete;

    // Lock-free task submission.
    void post(Task task) {
        if (!task || stopping_.load(std::memory_order_acquire)) return;
        queue_.enqueue(std::move(task));
        sem_.release();
    }

    [[nodiscard]] std::size_t worker_count() const noexcept { return workers_.size(); }

    void stop() {
        bool expected = false;
        if (!stopping_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
            return;
        }
        for (auto& w : workers_) {
            w.request_stop();
        }
        for (std::size_t i = 0; i < workers_.size(); ++i) {
            sem_.release();
        }
        workers_.clear();
    }

private:
    void worker_loop(std::stop_token st) {
        while (true) {
            sem_.acquire();
            Task task;
            if (queue_.try_dequeue(task)) {
                if (task) task();
                continue;
            }
            if (st.stop_requested() || stopping_.load(std::memory_order_acquire)) {
                // Drain any tasks already enqueued before exiting.
                while (queue_.try_dequeue(task)) {
                    if (task) task();
                }
                break;
            }
        }
    }

    moodycamel::ConcurrentQueue<Task> queue_;
    std::counting_semaphore<> sem_{0};
    std::atomic<bool> stopping_{false};
    std::vector<std::jthread> workers_;
};

} // namespace cclash::infra
