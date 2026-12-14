#include <array>
#include <cassert>
#include <chrono>
#include <fstream>
#include <iostream>
#include <numeric>
#include <string>
#include <vector>

#include <wasmtime.h>

#ifdef NDEBUG
#error Run the benchmark with assertions enabled
#endif

struct Snapshot {
    std::array<int, 256> values{};
    int calls{};
};

wasm_trap_t *lookup(void *state, wasmtime_caller_t *, const wasmtime_val_t *args,
                    size_t arity, wasmtime_val_t *output, size_t results) {
    assert(results == 1);

    auto &snapshot = *static_cast<Snapshot *>(state);
    int first = args[0].of.i32;
    int count = arity == 2 ? args[1].of.i32 : 1;

    ++snapshot.calls;
    output->kind = WASMTIME_I32;
    output->of.i32 = -1;

    if (first < 1 || first > 256 || count < 0 || count > 257 - first) {
        return nullptr;
    }

    auto start = snapshot.values.begin() + (first - 1);
    output->of.i32 = std::accumulate(start, start + count, 0);

    return nullptr;
}

wasm_trap_t *unexpected(void *, wasmtime_caller_t *, const wasmtime_val_t *,
                        size_t, wasmtime_val_t *, size_t) {
    return wasmtime_trap_new("unexpected", 10);
}

void bind_import(wasmtime_linker_t *linker, Snapshot &snapshot, std::string name) {
    auto signature = name == "sum_range"
        ? wasm_functype_new_2_1(wasm_valtype_new_i32(), wasm_valtype_new_i32(),
                                wasm_valtype_new_i32())
        : wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_i32());

    auto callback = name == "read" || name == "sum_range" ? lookup : unexpected;
    auto error = wasmtime_linker_define_func(linker, "probe_v1", 8, name.data(), name.size(),
                                             signature, callback, &snapshot, nullptr);
    assert(!error);

    wasm_functype_delete(signature);
}

void measure(wasmtime_context_t *context, wasmtime_instance_t &instance, Snapshot &snapshot,
             std::string guest, std::string method, int count, int sample) {
    wasmtime_extern_t item;
    assert(wasmtime_instance_export_get(context, &instance, method.data(), method.size(), &item));
    assert(item.kind == WASMTIME_EXTERN_FUNC);

    wasmtime_val_t argument{};
    argument.kind = WASMTIME_I32;
    argument.of.i32 = count;

    int iterations = 20000 / (count + 1);
    int expected = count * (count + 1) / 2;
    snapshot.calls = 0;

    auto start = std::chrono::steady_clock::now();

    for (int index = 0; index < iterations; ++index) {
        wasm_trap_t *trap = nullptr;
        wasmtime_val_t result{};
        auto error = wasmtime_func_call(context, &item.of.func, &argument, 1, &result, 1, &trap);

        assert(!error && !trap);
        assert(result.of.i32 == expected);
    }

    auto elapsed = std::chrono::steady_clock::now() - start;
    assert(snapshot.calls == iterations * (method == "batch" ? 1 : count));

    if (sample >= 0) {
        double nanos = std::chrono::duration<double, std::nano>(elapsed).count();

        std::cout << guest << ',' << method << ',' << count << ',' << sample << ','
                  << iterations << ',' << snapshot.calls << ',' << nanos / iterations << '\n';
    }

    wasmtime_extern_delete(&item);
}

void run(wasm_engine_t *engine, std::string folder, std::string guest) {
    std::ifstream input(folder + "/" + guest + ".wasm", std::ios::binary);
    assert(input);

    std::vector<uint8_t> bytes(std::istreambuf_iterator<char>(input), {});
    wasmtime_module_t *module = nullptr;
    assert(!wasmtime_module_new(engine, bytes.data(), bytes.size(), &module));

    Snapshot snapshot;
    std::iota(snapshot.values.begin(), snapshot.values.end(), 1);

    auto linker = wasmtime_linker_new(engine);

    for (auto name : {"read", "sum_range", "defer", "subscribe"}) {
        bind_import(linker, snapshot, name);
    }

    auto store = wasmtime_store_new(engine, nullptr, nullptr);
    auto context = wasmtime_store_context(store);
    assert(!wasmtime_context_set_fuel(context, 10000000000ULL));

    wasmtime_instance_t instance;
    wasm_trap_t *trap = nullptr;
    assert(!wasmtime_linker_instantiate(linker, context, module, &instance, &trap));
    assert(!trap);

    for (int count : {1, 4, 16, 64, 256}) {
        for (int sample = -1; sample < 11; ++sample) {
            bool scalar_first = sample % 2 == 0;

            measure(context, instance, snapshot, guest, scalar_first ? "scalar" : "batch", count, sample);
            measure(context, instance, snapshot, guest, scalar_first ? "batch" : "scalar", count, sample);
        }
    }

    wasmtime_store_delete(store);
    wasmtime_linker_delete(linker);
    wasmtime_module_delete(module);
}

int main(int argc, char **argv) {
    assert(argc == 2);

    auto config = wasm_config_new();
    wasmtime_config_consume_fuel_set(config, true);

    auto engine = wasm_engine_new_with_config(config);
    std::cout << "guest,method,count,sample,iterations,callbacks,ns_per_call\n";

    for (auto guest : {"wat", "rust", "cpp", "assemblyscript"}) {
        run(engine, argv[1], guest);
    }

    wasm_engine_delete(engine);
}
