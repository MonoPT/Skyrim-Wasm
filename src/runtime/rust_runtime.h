#pragma once

#include <cstddef>
#include <cstdint>

// Test build only. A non-null handle is owned by the creating thread.
// Release it exactly once. Never call concurrently or after release.
struct RustSession;

struct RustReply {
    std::uint64_t ticket;
    std::int32_t status;
    std::uint32_t bits;
};

static_assert(sizeof(RustReply) == 16);
using RustSave = std::uint8_t[65560];

enum class RustAction : std::uint32_t { Start, Resume, Cancel, Save, Reload };

// The module is borrowed for this call. Invalid input returns null.
extern "C" RustSession *skyrim_runtime_new_v1(std::uint32_t version, const std::uint8_t *module,
                                              std::uint32_t length, std::uint64_t fuel);
// Status 0 means success (Int return bits on completion). Status 1 requests
// a wait with Float seconds in bits. Errors are invalid module (-1), invalid
// request (-2), fuel (-3), trap (-4), stale (-5), bad save (-6), internal (-7).
// Save writes and Reload reads the disjoint caller-owned image during this call.
extern "C" RustReply skyrim_runtime_step_v1(RustSession *session, RustAction action,
                                            std::int32_t input = 0, std::uint64_t ticket = 0,
                                            RustSave *image = nullptr);
extern "C" void skyrim_runtime_free_v1(RustSession *session);

// Host-callback Wasmtime execution handles owned by Rust (`wasm-runtime::host`).
struct RustHostGuest;
struct RustPreparedHost;

struct RustHostBuffer {
    std::uint8_t *ptr;
    std::size_t len;
    std::size_t cap;
};

struct RustScalarArg {
    std::uint32_t kind;
    std::uint32_t raw_bits;
    const std::uint8_t *str_ptr;
    std::size_t str_len;
};

static_assert(sizeof(RustScalarArg) == 24);

struct RustScalarResult {
    std::uint32_t kind;
    std::uint32_t raw_bits;
    RustHostBuffer str_buf;
    std::uint64_t store_ns;
    std::uint64_t exec_ns;
};

extern "C" void skyrim_host_buffer_free_v1(RustHostBuffer buffer);

extern "C" RustHostGuest *skyrim_host_guest_new_v1(const std::uint8_t *wasm_ptr,
                                                   std::size_t wasm_len, RustHostBuffer *out_err);
extern "C" bool skyrim_host_guest_invoke_v1(RustHostGuest *guest, std::int32_t input,
                                            std::int32_t *out_value, RustHostBuffer *out_err);
extern "C" void skyrim_host_guest_free_v1(RustHostGuest *guest);

extern "C" RustPreparedHost *skyrim_host_prepared_new_v1(const std::uint8_t *wasm_ptr,
                                                         std::size_t wasm_len,
                                                         RustHostBuffer *out_err);
extern "C" void skyrim_host_prepared_free_v1(RustPreparedHost *host);

extern "C" bool
skyrim_host_prepared_invoke_scalar_v1(const RustPreparedHost *host, const RustScalarArg *args_ptr,
                                      std::size_t args_len, std::uint32_t expected_return,
                                      const void *callbacks, RustScalarResult *out_result,
                                      RustHostBuffer *out_err);

extern "C" bool skyrim_host_prepared_invoke_with_host_v1(const RustPreparedHost *host,
                                                         std::int32_t input, const void *callbacks,
                                                         std::int32_t *out_value,
                                                         RustHostBuffer *out_err);

extern "C" bool skyrim_host_prepared_resumable_step_v1(
    const RustPreparedHost *host, const std::uint8_t *snapshot_ptr, std::size_t snapshot_len,
    std::uint32_t state_ptr, const RustScalarArg *initial_args_ptr, std::size_t initial_args_len,
    std::int32_t resume_dst_local, const RustScalarArg *resume_value, std::uint32_t expected_return,
    const void *callbacks, std::int32_t *out_status, RustHostBuffer *out_snapshot,
    RustScalarResult *out_return, RustHostBuffer *out_err);
