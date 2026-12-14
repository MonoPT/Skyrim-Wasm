#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <thread>
#include <unistd.h>
#include <vector>
#include <wasmtime.h>

using Clock = std::chrono::steady_clock;
double elapsed(Clock::time_point start) {
    return std::chrono::duration<double, std::micro>(Clock::now() - start).count();
}

struct Memory {
    long virtualKiB;
    long residentKiB;
};

Memory measure() {
    long pages, resident;
    std::ifstream input("/proc/self/statm");
    input >> pages >> resident;
    assert(input);
    long scale = sysconf(_SC_PAGESIZE) / 1024;
    return {pages * scale, resident * scale};
}

struct Task {
    wasmtime_store_t *store{};
    wasmtime_call_future_t *future{};
    wasmtime_func_t function{};
    wasmtime_val_t result{};
    wasm_trap_t *trap{};
    wasmtime_error_t *error{};
    bool ready{};
    unsigned released{};
};

bool pollWait(void *data) {
    return static_cast<Task *>(data)->ready;
}

void releaseWait(void *data) {
    static_cast<Task *>(data)->released++;
}

void suspend(void *, wasmtime_caller_t *caller, const wasmtime_val_t *, size_t, wasmtime_val_t *,
             size_t, wasm_trap_t **, wasmtime_async_continuation_t *next) {
    next->env = wasmtime_context_get_data(wasmtime_caller_context(caller));
    next->callback = pollWait;
    next->finalizer = releaseWait;
}

struct Completion {
    int index;
    int generation;
};

int main(int argc, char **argv) {
    assert(argc == 4);
    int count = std::stoi(argv[1]);
    bool pooled = std::stoi(argv[2]);
    bool touch = std::stoi(argv[3]);
    assert(count >= 4 && count <= 2048 && count % 4 == 0);
    auto config = wasm_config_new();
    if (pooled) {
        auto pool = wasmtime_pooling_allocation_config_new();
        wasmtime_pooling_allocation_config_total_core_instances_set(pool, count);
        wasmtime_pooling_allocation_config_total_memories_set(pool, count);
        wasmtime_pooling_allocation_config_total_stacks_set(pool, count);
        wasmtime_pooling_allocation_strategy_set(config, pool);
        wasmtime_pooling_allocation_config_delete(pool);
    }
    auto engine = wasm_engine_new_with_config(config);
    assert(engine);
    std::string wat = R"((module
        (import "h" "wait" (func $wait))
        (memory 1)
        (func (export "start") (result i32)
    )";
    if (touch) {
        wat += "i32.const 0 i32.const 1 i32.const 65536 memory.fill ";
    }
    wat += "call $wait i32.const 42))";
    wasm_byte_vec_t bytes;
    assert(!wasmtime_wat2wasm(wat.data(), wat.size(), &bytes));
    wasmtime_module_t *module = nullptr;
    assert(!wasmtime_module_new(engine, (uint8_t *)bytes.data, bytes.size, &module));
    auto linker = wasmtime_linker_new(engine);
    auto type = wasm_functype_new_0_0();
    assert(!wasmtime_linker_define_async_func(linker, "h", 1, "wait", 4, type, suspend, nullptr,
                                              nullptr));
    auto baseline = measure();

    for (int round = 1; round <= 3; ++round) {
        std::vector<Task> tasks(count);
        auto start = Clock::now();
        for (auto &task : tasks) {
            task.store = wasmtime_store_new(engine, &task, nullptr);
            auto context = wasmtime_store_context(task.store);
            wasmtime_instance_t instance;
            auto init = wasmtime_linker_instantiate_async(linker, context, module, &instance,
                                                          &task.trap, &task.error);
            assert(wasmtime_call_future_poll(init));
            wasmtime_call_future_delete(init);
            assert(!task.trap && !task.error);
            wasmtime_extern_t item;
            assert(wasmtime_instance_export_get(context, &instance, "start", 5, &item));
            task.function = item.of.func;
            task.future = wasmtime_func_call_async(context, &task.function, nullptr, 0,
                                                   &task.result, 1, &task.trap, &task.error);
            assert(!wasmtime_call_future_poll(task.future));
        }
        double setup = elapsed(start);
        auto active = measure();
        start = Clock::now();
        for (int i = 0; i < count; i += 4) {
            wasmtime_call_future_delete(tasks[i].future);
            tasks[i].future = nullptr;
        }
        double cancel = elapsed(start);

        // Producers only post identifiers. The owner alone touches Wasmtime.
        std::vector<Completion> queue;
        std::mutex lock;
        std::vector<std::thread> producers;
        for (int lane = 0; lane < 4; ++lane) {
            producers.emplace_back([&, lane] {
                for (int i = lane; i < count; i += 4) {
                    std::lock_guard guard(lock);
                    queue.push_back({i, round - 1});
                    queue.push_back({i, round});
                    queue.push_back({i, round});
                }
            });
        }
        for (auto &producer : producers) {
            producer.join();
        }
        int completed = 0;
        std::vector<double> timings;
        timings.reserve(count);
        start = Clock::now();
        for (auto event : queue) {
            auto &task = tasks[event.index];
            if (event.generation != round || !task.future) {
                continue;
            }
            auto begin = Clock::now();
            task.ready = true;
            assert(wasmtime_call_future_poll(task.future));
            wasmtime_call_future_delete(task.future);
            task.future = nullptr;
            assert(!task.trap && !task.error && task.result.of.i32 == 42);
            ++completed;
            timings.push_back(elapsed(begin));
        }
        double drain = elapsed(start);
        assert(completed == count * 3 / 4);
        std::sort(timings.begin(), timings.end());
        for (auto &task : tasks) {
            assert(task.released == 1);
            wasmtime_store_delete(task.store);
        }
        auto after = measure();
        printf("%d,%d,%d,%d,%ld,%ld,%ld,%ld,%.3f,%.3f,%.3f,%.3f,%.3f\n", count, pooled, touch,
               round, baseline.residentKiB, active.residentKiB, after.residentKiB,
               active.virtualKiB, setup / count, cancel / (count / 4), drain,
               timings[timings.size() / 2], timings[timings.size() * 99 / 100]);
    }
    wasm_functype_delete(type);
    wasm_byte_vec_delete(&bytes);
    wasmtime_linker_delete(linker);
    wasmtime_module_delete(module);
    wasm_engine_delete(engine);
}
