#pragma once

#include <cstddef>
#include <cstdint>

inline constexpr std::uint32_t kSkyrimWasmApiVersion = 1;
inline constexpr std::uint32_t kSkyrimWasmApiMessageType = 0x5741534DU; // 'WASM'

struct SkyrimWasmApiV1 {
    std::uint32_t api_version;
    std::uint32_t struct_size;

    // Compiles `wasm_bytes` and binds `mod_id` to `(script_name, function_name)` (Int -> Int).
    // Returns false and writes a short NUL-terminated message to `error_buf` on failure.
    bool (*register_guest)(const char *mod_id, const std::uint8_t *wasm_bytes, std::size_t wasm_len,
                           const char *script_name, const char *function_name, char *error_buf,
                           std::size_t error_buf_len);

    // Removes all routes owned by `mod_id`. Returns true if at least one route was removed.
    bool (*unregister_guest)(const char *mod_id);

    // Returns the number of currently registered external guest routes.
    std::uint32_t (*registered_guest_count)();
};

extern "C" using SkyrimWasmGetApiV1Fn = const SkyrimWasmApiV1 * (*)();
