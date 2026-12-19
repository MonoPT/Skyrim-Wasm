#include <atomic>
#include <cstdio>
#include <memory>
#include <thread>
#include <vector>

#include "../src/plugin/concurrency_primitives.h"

namespace {

bool TestReentrantSpinLock() {
    skyrim_wasm::ReentrantSpinLockView lock{0, 0};
    std::int64_t shared_counter = 0;
    constexpr int kThreads = 8;
    constexpr int kIters = 10000;

    std::vector<std::thread> threads;
    threads.reserve(kThreads);
    for (int t = 0; t < kThreads; ++t) {
        const std::int32_t tid = t + 1;
        threads.emplace_back([&lock, &shared_counter, tid]() {
            for (int i = 0; i < kIters; ++i) {
                skyrim_wasm::ReentrantSpinLockGuard outer(&lock, tid);
                skyrim_wasm::ReentrantSpinLockGuard inner(&lock, tid);
                ++shared_counter;
            }
        });
    }
    for (auto &th : threads) {
        th.join();
    }
    const bool ok =
        shared_counter == static_cast<std::int64_t>(kThreads) * kIters &&
        lock.owning_thread == 0 && lock.lock_count == 0;
    if (!ok) {
        std::fprintf(stderr, "ReentrantSpinLock failed: counter=%lld owner=%d count=%d\n",
                     static_cast<long long>(shared_counter), lock.owning_thread, lock.lock_count);
    }
    return ok;
}

bool TestMainThreadTaskCancelRace() {
    constexpr int kIters = 500;
    for (int i = 0; i < kIters; ++i) {
        std::atomic<std::uint64_t> epoch{1};
        auto state = std::make_shared<skyrim_wasm::MainThreadTaskState>();
        int local_target = 0;
        std::atomic<bool> fn_ran{false};
        std::atomic<bool> waiter_done{false};

        std::thread worker([&]() {
            skyrim_wasm::ExecuteMainThreadTaskState(
                1, state,
                [&]() {
                    // Only safe to touch local_target if waiter stayed alive until done.
                    if (waiter_done.load(std::memory_order_acquire)) {
                        return false;
                    }
                    fn_ran.store(true, std::memory_order_release);
                    local_target = 42;
                    return true;
                },
                [&]() { return epoch.load(std::memory_order_acquire); });
        });

        if ((i % 2) == 0) {
            epoch.store(2, std::memory_order_release);
        }
        const bool ok = skyrim_wasm::WaitMainThreadTaskState(
            1, state, [&]() { return epoch.load(std::memory_order_acquire); },
            [](std::int64_t) {});
        waiter_done.store(true, std::memory_order_release);
        worker.join();

        if (ok && local_target != 42) {
            std::fprintf(stderr, "MainThreadTaskState ok=true but local_target=%d\n", local_target);
            return false;
        }
        if (!ok && fn_ran.load(std::memory_order_acquire)) {
            std::fprintf(stderr, "MainThreadTaskState cancelled after fn ran!\n");
            return false;
        }
    }
    return true;
}

bool TestSerialWorkQueueOrderingAndDrain() {
    skyrim_wasm::SerialWorkQueue q;
    std::vector<int> seen;
    seen.reserve(200);
    for (int i = 0; i < 200; ++i) {
        q.Enqueue([&seen, i]() { seen.push_back(i); });
    }
    q.Shutdown();
    if (seen.size() != 200) {
        std::fprintf(stderr, "SerialWorkQueue lost items: got %zu expected 200\n", seen.size());
        return false;
    }
    for (int i = 0; i < 200; ++i) {
        if (seen[static_cast<std::size_t>(i)] != i) {
            std::fprintf(stderr, "SerialWorkQueue out of order at %d: got %d\n", i,
                         seen[static_cast<std::size_t>(i)]);
            return false;
        }
    }
    return true;
}

} // namespace

int main() {
    if (!TestReentrantSpinLock()) {
        return 1;
    }
    if (!TestMainThreadTaskCancelRace()) {
        return 2;
    }
    if (!TestSerialWorkQueueOrderingAndDrain()) {
        return 3;
    }
    std::puts("Concurrency primitives tests passed.");
    return 0;
}
