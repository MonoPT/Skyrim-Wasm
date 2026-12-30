#pragma once

#include <cstdint>

// Returned by value. No pointers survive the call and no deallocator is needed.
// Status 0 is success, 1 is an ABI mismatch and 2 is an internal failure.
struct RustModuleV1 {
    std::uint32_t status;
    std::uint32_t length;
    std::uint8_t bytes[64];
};

static_assert(sizeof(RustModuleV1) == 72);

extern "C" RustModuleV1 skyrim_compile_add_v1(std::uint32_t version, std::int32_t constant);
