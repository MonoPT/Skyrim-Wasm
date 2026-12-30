#pragma once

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
