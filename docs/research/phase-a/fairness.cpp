#include <array>
#include <cassert>
#include <cstdio>
#include <deque>
#include <string>
#include <wasmtime.h>

struct Job {
    wasmtime_store_t *store{};
    wasmtime_func_t function{};
    wasmtime_call_future_t *future{};
    wasmtime_val_t result{};
    wasm_trap_t *trap{};
    wasmtime_error_t *error{};
    int polls{};
};

int main() {
    auto config = wasm_config_new();
    wasmtime_config_consume_fuel_set(config, true);
    auto engine = wasm_engine_new_with_config(config);
    auto linker = wasmtime_linker_new(engine);
    std::string wat = R"((module
        (func (export "spin") (result i32) (loop br 0) i32.const 0)
        (func (export "fast") (result i32) i32.const 42)))";
    wasm_byte_vec_t bytes;
    assert(!wasmtime_wat2wasm(wat.data(), wat.size(), &bytes));
    wasmtime_module_t *module = nullptr;
    assert(!wasmtime_module_new(engine, (uint8_t *)bytes.data, bytes.size, &module));
    std::array<Job, 64> jobs{};
    std::deque<size_t> runnable;
    auto submit = [&](size_t index) {
        if (runnable.size() >= jobs.size()) {
            return false;
        }
        runnable.push_back(index);
        return true;
    };
    for (size_t index = 0; index < jobs.size(); ++index) {
        Job &job = jobs[index];
        job.store = wasmtime_store_new(engine, nullptr, nullptr);
        auto context = wasmtime_store_context(job.store);
        assert(!wasmtime_context_set_fuel(context, 10000));
        assert(!wasmtime_context_fuel_async_yield_interval(context, 1000));
        wasmtime_instance_t instance;
        auto init = wasmtime_linker_instantiate_async(linker, context, module, &instance,
                                                      &job.trap, &job.error);
        assert(wasmtime_call_future_poll(init));
        wasmtime_call_future_delete(init);
        assert(!job.error);
        assert(!job.trap);
        wasmtime_extern_t item;
        const char *name = index % 2 == 0 ? "spin" : "fast";
        assert(wasmtime_instance_export_get(context, &instance, name, 4, &item));
        job.function = item.of.func;
        job.future = wasmtime_func_call_async(context, &job.function, nullptr, 0, &job.result, 1,
                                              &job.trap, &job.error);
        assert(submit(index));
    }
    assert(!submit(64));
    int completed = 0;
    int exhausted = 0;
    while (!runnable.empty()) {
        auto index = runnable.front();
        runnable.pop_front();
        Job &job = jobs[index];
        ++job.polls;
        if (!wasmtime_call_future_poll(job.future)) {
            assert(submit(index));
            continue;
        }
        wasmtime_call_future_delete(job.future);
        assert(!job.error);
        if (index % 2 == 0) {
            wasmtime_trap_code_t code;
            assert(job.trap && wasmtime_trap_code(job.trap, &code));
            assert(code == WASMTIME_TRAP_CODE_OUT_OF_FUEL);
            assert(completed == 32);
            wasm_trap_delete(job.trap);
            ++exhausted;
        } else {
            assert(!job.trap && job.polls == 1 && job.result.of.i32 == 42);
            ++completed;
        }
        wasmtime_store_delete(job.store);
    }
    assert(completed == 32 && exhausted == 32);
    printf("32 fast calls finished before 32 traps. First loop took %d polls. Overflow rejected.\n",
           jobs[0].polls);
    wasmtime_linker_delete(linker);
    wasmtime_module_delete(module);
    wasm_byte_vec_delete(&bytes);
    wasm_engine_delete(engine);
}
