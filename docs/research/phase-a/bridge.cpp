#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <wasmtime.h>

struct Request {
    uint32_t version;
    uint32_t size;
    uint64_t ticket;
    uint32_t offset;
    uint32_t length;
};
static_assert(sizeof(Request) == 24);
static_assert(offsetof(Request, ticket) == 8);
extern "C" int32_t inspect(const Request *, const uint8_t *, size_t, uint64_t *);
extern "C" int32_t panic_probe();

int main() {
    auto engine = wasm_engine_new();
    auto store = wasmtime_store_new(engine, nullptr, nullptr);
    auto context = wasmtime_store_context(store);
    wasm_memorytype_t *type = nullptr;
    assert(!wasmtime_memorytype_new(1, true, 2, false, false, 16, &type));
    wasmtime_memory_t memory;
    assert(!wasmtime_memory_new(context, type, &memory));
    wasm_memorytype_delete(type);
    uint64_t output = 0;
    Request input{1, 24, 0x100000001ULL, 65535, 1};
    auto invoke = [&] {
        auto buffer = wasmtime_memory_data(context, &memory);
        auto size = wasmtime_memory_data_size(context, &memory);
        return inspect(&input, buffer, size, &output);
    };
    wasmtime_memory_data(context, &memory)[65535] = 42;
    assert(invoke() == 0 && output == (input.ticket ^ 42));
    input.length = 2;
    assert(invoke() == 3);
    uint64_t previous = 0;
    assert(!wasmtime_memory_grow(context, &memory, 1, &previous));
    assert(previous == 1);
    wasmtime_memory_data(context, &memory)[65536] = 1;
    assert(invoke() == 0 && output == (input.ticket ^ 43));
    input.offset = 131072;
    input.length = 0;
    assert(invoke() == 0 && output == input.ticket);
    input.offset = UINT32_MAX;
    input.length = 2;
    assert(invoke() == 3);
    input.version = 2;
    assert(invoke() == 2);
    input.version = 1;
    input.size = 16;
    assert(invoke() == 2);
    assert(inspect(nullptr, nullptr, 0, &output) == 1);
    assert(output == input.ticket);
    assert(panic_probe() == 4);
    input = {1, 24, 11, 65535, 2};
    assert(invoke() == 0 && output == (11 ^ 43));
    wasmtime_store_delete(store);
    wasm_engine_delete(engine);
    puts("ABI and recovery checks passed.");
}
