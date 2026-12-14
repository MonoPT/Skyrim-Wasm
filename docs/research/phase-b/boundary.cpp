#include <cassert>
#include <chrono>
#include <iostream>
#include <string>
#include <wasmtime.h>

struct Counter {
    uint64_t calls{};
};

wasm_trap_t *add(void *state, wasmtime_caller_t *, const wasmtime_val_t *args, size_t count,
                 wasmtime_val_t *out, size_t results) {
    assert(count == 2 && results == 1);

    auto counter = static_cast<Counter *>(state);
    ++counter->calls;

    out->kind = WASMTIME_I32;
    out->of.i32 = args[0].of.i32 + args[1].of.i32;

    return nullptr;
}

int main() {
    const std::string wat = R"((module
        (import "probe" "add" (func $add (param i32 i32) (result i32)))
        (func (export "run") (param $limit i32) (result i32)
            (local $index i32)
            (local $sum i32)

            block $done
                loop $again
                    local.get $index
                    local.get $limit
                    i32.ge_s
                    br_if $done

                    local.get $sum
                    local.get $index
                    call $add
                    local.set $sum

                    local.get $index
                    i32.const 1
                    i32.add
                    local.set $index
                    br $again
                end
            end

            local.get $sum
        )
    ))";

    auto config = wasm_config_new();
    wasmtime_config_consume_fuel_set(config, true);

    auto engine = wasm_engine_new_with_config(config);
    auto store = wasmtime_store_new(engine, nullptr, nullptr);
    auto context = wasmtime_store_context(store);
    assert(!wasmtime_context_set_fuel(context, 10000000000ULL));

    wasm_byte_vec_t bytes;
    assert(!wasmtime_wat2wasm(wat.data(), wat.size(), &bytes));

    wasmtime_module_t *module = nullptr;
    auto data = reinterpret_cast<uint8_t *>(bytes.data);
    assert(!wasmtime_module_new(engine, data, bytes.size, &module));

    Counter counter;
    auto linker = wasmtime_linker_new(engine);
    auto signature = wasm_functype_new_2_1(wasm_valtype_new_i32(), wasm_valtype_new_i32(),
                                          wasm_valtype_new_i32());

    auto status = wasmtime_linker_define_func(linker, "probe", 5, "add", 3, signature, add,
                                               &counter, nullptr);
    assert(!status);

    wasmtime_instance_t instance;
    wasm_trap_t *trap = nullptr;

    assert(!wasmtime_linker_instantiate(linker, context, module, &instance, &trap));
    assert(!trap);

    wasmtime_extern_t item;
    assert(wasmtime_instance_export_get(context, &instance, "run", 3, &item));

    std::cout << "limit,calls,sample,callbacks,host_loop_ns\n";

    for (int limit : {0, 1, 4, 16, 64, 256, 1024, 4096}) {
        for (int sample = -1; sample < 11; ++sample) {
            int calls = std::max(40, 100000 / (limit + 1));
            counter.calls = 0;

            wasmtime_val_t arg{};
            arg.kind = WASMTIME_I32;
            arg.of.i32 = limit;

            auto start = std::chrono::steady_clock::now();

            for (int i = 0; i < calls; ++i) {
                wasmtime_val_t result{};
                auto error = wasmtime_func_call(context, &item.of.func, &arg, 1, &result, 1, &trap);

                assert(!error && !trap);
                assert(result.of.i32 == limit * (limit - 1) / 2);
            }

            auto elapsed = std::chrono::steady_clock::now() - start;
            assert(counter.calls == static_cast<uint64_t>(limit) * calls);

            if (sample >= 0) {
                double nanos = std::chrono::duration<double, std::nano>(elapsed).count();

                std::cout << limit << ',' << calls << ',' << sample << ',' << counter.calls
                          << ',' << nanos / calls << '\n';
            }
        }
    }

    wasm_functype_delete(signature);
    wasmtime_linker_delete(linker);
    wasmtime_store_delete(store);
    wasmtime_module_delete(module);
    wasm_byte_vec_delete(&bytes);
    wasm_engine_delete(engine);
}
