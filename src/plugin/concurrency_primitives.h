#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace skyrim_wasm {

struct ReentrantSpinLockView {
    std::int32_t owning_thread;
    std::int32_t lock_count;
};

static_assert(sizeof(ReentrantSpinLockView) == 8);

class ReentrantSpinLockGuard {
  public:
    ReentrantSpinLockGuard(ReentrantSpinLockView *lock, std::int32_t tid) : lock_(lock) {
        std::atomic_ref<std::int32_t> owner(lock_->owning_thread);
        std::atomic_ref<std::int32_t> count(lock_->lock_count);
        if (owner.load(std::memory_order_acquire) == tid) {
            count.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        std::uint32_t spins = 0;
        std::int32_t expected = 0;
        while (!count.compare_exchange_weak(expected, 1, std::memory_order_acquire,
                                            std::memory_order_relaxed)) {
            expected = 0;
            if (++spins >= 10000) {
                std::this_thread::yield();
            }
        }
        owner.store(tid, std::memory_order_release);
    }

    ~ReentrantSpinLockGuard() {
        std::atomic_ref<std::int32_t> owner(lock_->owning_thread);
        std::atomic_ref<std::int32_t> count(lock_->lock_count);
        // Clear owning_thread BEFORE releasing lock_count so a new owner cannot be clobbered.
        if (count.load(std::memory_order_relaxed) == 1) {
            owner.store(0, std::memory_order_release);
        }
        count.fetch_sub(1, std::memory_order_release);
    }

    ReentrantSpinLockGuard(const ReentrantSpinLockGuard &) = delete;
    ReentrantSpinLockGuard &operator=(const ReentrantSpinLockGuard &) = delete;

  private:
    ReentrantSpinLockView *lock_;
};

struct MainThreadTaskState {
    std::mutex mtx;
    std::condition_variable cv;
    bool done{false};
    bool ok{false};
    bool running{false};
    bool cancelled{false};
};

// Executes fn() only if the caller has not cancelled and the epoch still matches.
// Releases state->mtx before invoking fn() while marking running=true so the caller
// waits for fn() to finish before destroying any stack-captured references.
template <typename Fn, typename EpochFn>
void ExecuteMainThreadTaskState(std::uint64_t expected_epoch,
                                const std::shared_ptr<MainThreadTaskState> &state, Fn &&fn,
                                EpochFn &&current_epoch) {
    {
        std::lock_guard<std::mutex> lock(state->mtx);
        if (state->cancelled || expected_epoch != current_epoch()) {
            state->done = true;
            state->cv.notify_one();
            return;
        }
        state->running = true;
    }
    const bool ok = fn();
    {
        std::lock_guard<std::mutex> lock(state->mtx);
        state->ok = ok;
        state->done = true;
    }
    state->cv.notify_one();
}

// Waits for state->done. If the epoch changes before execution begins, cancels
// the task under lock and returns false immediately. If execution already started,
// waits until done so caller stack locals stay alive until fn() returns.
template <typename EpochFn, typename SlowFn>
bool WaitMainThreadTaskState(std::uint64_t expected_epoch,
                             const std::shared_ptr<MainThreadTaskState> &state,
                             EpochFn &&current_epoch, SlowFn &&on_slow) {
    const auto wait_start = std::chrono::steady_clock::now();
    bool logged_slow = false;
    std::unique_lock<std::mutex> lock(state->mtx);
    while (!state->done) {
        if (!state->running && expected_epoch != current_epoch()) {
            state->cancelled = true;
            return false;
        }
        state->cv.wait_for(lock, std::chrono::milliseconds(10));
        if (!state->done && !logged_slow) {
            const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                        std::chrono::steady_clock::now() - wait_start)
                                        .count();
            if (elapsed_ms >= 50) {
                on_slow(elapsed_ms);
                logged_slow = true;
            }
        }
    }
    return state->ok;
}

class SerialWorkQueue {
  public:
    SerialWorkQueue() = default;

    ~SerialWorkQueue() {
        Shutdown();
    }

    SerialWorkQueue(const SerialWorkQueue &) = delete;
    SerialWorkQueue &operator=(const SerialWorkQueue &) = delete;

    void Enqueue(std::function<void()> job) {
        {
            std::lock_guard<std::mutex> lock(mtx_);
            if (stopping_) {
                return;
            }
            if (!started_) {
                started_ = true;
                worker_ = std::thread([this]() { WorkerLoop(); });
            }
            queue_.push_back(std::move(job));
        }
        cv_.notify_one();
    }

    void Shutdown() {
        std::thread to_join;
        {
            std::lock_guard<std::mutex> lock(mtx_);
            if (stopping_) {
                return;
            }
            stopping_ = true;
            if (worker_.joinable()) {
                to_join = std::move(worker_);
            }
        }
        cv_.notify_all();
        if (to_join.joinable()) {
            to_join.join();
        }
    }

  private:
    void WorkerLoop() {
        for (;;) {
            std::function<void()> task;
            {
                std::unique_lock<std::mutex> lk(mtx_);
                cv_.wait(lk, [this]() { return stopping_ || !queue_.empty(); });
                if (queue_.empty() && stopping_) {
                    return;
                }
                task = std::move(queue_.front());
                queue_.pop_front();
            }
            if (task) {
                task();
            }
        }
    }

    std::mutex mtx_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> queue_;
    std::thread worker_;
    bool started_{false};
    bool stopping_{false};
};

} // namespace skyrim_wasm
