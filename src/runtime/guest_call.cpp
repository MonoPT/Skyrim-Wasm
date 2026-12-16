#include "guest_call.h"

#include <chrono>
#include <stdexcept>
#include <string>

#include <wasmtime.h>

namespace skyrim_wasm::runtime {
namespace {

void check(wasmtime_error_t *error) {
    if (!error) {
        return;
    }

    wasm_name_t message;
    wasmtime_error_message(error, &message);
    std::string detail(message.data, message.size);

    wasm_name_delete(&message);
    wasmtime_error_delete(error);

    throw std::runtime_error(detail);
}

void checkTrap(wasm_trap_t *trap) {
    if (!trap) {
        return;
    }

    wasm_name_t message;
    wasm_trap_message(trap, &message);
    std::string detail(message.data, message.size);

    wasm_name_delete(&message);
    wasm_trap_delete(trap);

    throw std::runtime_error(detail);
}

int32_t invokeInContext(wasmtime_context_t *context, const wasmtime_func_t &function,
                        int32_t input) {
    check(wasmtime_context_set_fuel(context, 5000000));

    wasmtime_val_t argument{};
    argument.kind = WASMTIME_I32;
    argument.of.i32 = input;

    wasmtime_val_t result{};
    wasm_trap_t *trap = nullptr;
    check(wasmtime_func_call(context, &function, &argument, 1, &result, 1, &trap));
    checkTrap(trap);

    if (result.kind != WASMTIME_I32) {
        wasmtime_val_unroot(&result);
        throw std::runtime_error("Expected an i32 result");
    }

    return result.of.i32;
}

} // namespace

struct GuestCall::State {
    explicit State(std::span<const uint8_t> moduleBytes) {
        auto *config = wasm_config_new();
        wasmtime_config_consume_fuel_set(config, true);
        engine.reset(wasm_engine_new_with_config(config));

        wasmtime_module_t *compiled = nullptr;
        check(wasmtime_module_new(engine.get(), moduleBytes.data(), moduleBytes.size(), &compiled));
        module.reset(compiled);
        store.reset(wasmtime_store_new(engine.get(), nullptr, nullptr));

        wasmtime_store_limiter(store.get(), 4194304, 1024, 1, 1, 1);
        context = wasmtime_store_context(store.get());
        check(wasmtime_context_set_fuel(context, 5000000));

        wasmtime_instance_t instance{};
        wasm_trap_t *trap = nullptr;
        check(wasmtime_instance_new(context, module.get(), nullptr, 0, &instance, &trap));
        checkTrap(trap);

        wasmtime_extern_t entry{};
        if (!wasmtime_instance_export_get(context, &instance, "run", 3, &entry)) {
            throw std::runtime_error("Missing export run");
        }

        if (entry.kind != WASMTIME_EXTERN_FUNC) {
            wasmtime_extern_delete(&entry);
            throw std::runtime_error("Expected run to be a function");
        }

        function = entry.of.func;
        wasmtime_extern_delete(&entry);
    }

    // Member destruction releases the store before the module and engine.
    std::unique_ptr<wasm_engine_t, decltype(&wasm_engine_delete)> engine{nullptr,
                                                                         wasm_engine_delete};
    std::unique_ptr<wasmtime_module_t, decltype(&wasmtime_module_delete)> module{
        nullptr, wasmtime_module_delete};
    std::unique_ptr<wasmtime_store_t, decltype(&wasmtime_store_delete)> store{
        nullptr, wasmtime_store_delete};
    wasmtime_context_t *context = nullptr;
    wasmtime_func_t function{};
};

GuestCall::GuestCall(std::span<const uint8_t> moduleBytes)
    : state(std::make_unique<State>(moduleBytes)) {
}

GuestCall::~GuestCall() = default;

int32_t GuestCall::invoke(int32_t input) {
    return invokeInContext(state->context, state->function, input);
}

struct PreparedGuest::State {
    explicit State(std::span<const uint8_t> moduleBytes) {
        auto *config = wasm_config_new();
        wasmtime_config_consume_fuel_set(config, true);
        engine.reset(wasm_engine_new_with_config(config));

        wasmtime_module_t *compiled = nullptr;
        check(wasmtime_module_new(engine.get(), moduleBytes.data(), moduleBytes.size(), &compiled));
        module.reset(compiled);
    }

    // Member destruction releases the module before the engine.
    std::unique_ptr<wasm_engine_t, decltype(&wasm_engine_delete)> engine{nullptr,
                                                                         wasm_engine_delete};
    std::unique_ptr<wasmtime_module_t, decltype(&wasmtime_module_delete)> module{
        nullptr, wasmtime_module_delete};
};

PreparedGuest::PreparedGuest(std::span<const uint8_t> moduleBytes)
    : state(std::make_unique<State>(moduleBytes)) {
}

PreparedGuest::~PreparedGuest() = default;

int32_t PreparedGuest::invoke(int32_t input) const {
    return invokeTimed(input).value;
}

PreparedGuest::TimedResult PreparedGuest::invokeTimed(int32_t input) const {
    const auto t0 = std::chrono::steady_clock::now();

    std::unique_ptr<wasmtime_store_t, decltype(&wasmtime_store_delete)> store{
        wasmtime_store_new(state->engine.get(), nullptr, nullptr), wasmtime_store_delete};
    auto *context = wasmtime_store_context(store.get());
    wasmtime_store_limiter(store.get(), 4194304, 1024, 1, 1, 1);
    check(wasmtime_context_set_fuel(context, 5000000));

    wasmtime_instance_t instance{};
    wasm_trap_t *trap = nullptr;
    check(wasmtime_instance_new(context, state->module.get(), nullptr, 0, &instance, &trap));
    checkTrap(trap);

    wasmtime_extern_t entry{};
    if (!wasmtime_instance_export_get(context, &instance, "run", 3, &entry)) {
        throw std::runtime_error("Missing export run");
    }

    if (entry.kind != WASMTIME_EXTERN_FUNC) {
        wasmtime_extern_delete(&entry);
        throw std::runtime_error("Expected run to be a function");
    }

    const wasmtime_func_t function = entry.of.func;
    wasmtime_extern_delete(&entry);

    const auto t1 = std::chrono::steady_clock::now();
    const int32_t value = invokeInContext(context, function, input);
    const auto t2 = std::chrono::steady_clock::now();

    const auto store_ns = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    const auto exec_ns = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(t2 - t1).count());
    return TimedResult{value, store_ns, exec_ns};
}

} // namespace skyrim_wasm::runtime
