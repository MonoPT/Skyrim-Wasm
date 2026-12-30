#pragma once

#include <cstdint>

// Returned by value. No pointers survive the call and no deallocator is needed.
// Status 0 is success, 1 is an ABI mismatch 2 is an internal failure,
// and 3 is an unsupported opcode.
struct RustModuleV1 {
    std::uint32_t status;
    std::uint32_t length;
    std::uint8_t bytes[64];
};

static_assert(sizeof(RustModuleV1) == 72);

extern "C" RustModuleV1 skyrim_compile_add_v1(std::uint32_t version, std::int32_t constant);

extern "C" RustModuleV1 skyrim_compile_int_v1(std::uint32_t version, std::uint8_t opcode,
                                              std::int32_t constant);

// V2 uses caller-owned, zero-initialized buffers. The callee borrows both only
// during the call. Positive results are byte counts. Negative values indicate
// unsupported input (-1), invalid ABI (-2) or compiler failure (-3).
struct RustOperandV2 {
    std::uint32_t kind;
    std::int32_t value;
};

struct RustStepV2 {
    std::uint32_t opcode;
    std::uint32_t count;
    RustOperandV2 args[3];
};

struct RustProgramV2 {
    std::uint32_t slot_count;
    std::uint32_t step_count;
    std::uint8_t types[256];
    RustStepV2 steps[256];
};

struct RustOutputV2 {
    std::uint8_t bytes[32768];
};

static_assert(sizeof(RustStepV2) == 32);
static_assert(sizeof(RustProgramV2) == 8456);
static_assert(sizeof(RustOutputV2) == 32768);

extern "C" std::int32_t skyrim_compile_program_v2(std::uint32_t version, const RustProgramV2 *input,
                                                  RustOutputV2 *output);

// V3 host metadata tags are separate from packed scalar operand kinds.
inline constexpr std::uint32_t kRustMethod = 16;
inline constexpr std::uint32_t kRustPropertyHash = 17;
enum class RustSelfMethod : std::int32_t {
    QuestStage = 1,
    StageDone = 2,
    QuestCompleted = 3,
    GlobalValue = 4,
    PositionZ = 5,
};

// V3 reuses the bounded V2 buffers. Parameters occupy the first slots.
// Float operands carry raw IEEE 754 bits. Status and ownership rules are unchanged.
extern "C" std::int32_t skyrim_compile_program_v3(std::uint32_t version, const RustProgramV2 *input,
                                                  RustOutputV2 *output,
                                                  std::uint32_t parameter_count,
                                                  std::uint8_t result_type);

// V4 adds a caller-owned buffer borrowed only during compilation. Kind 2
// operands are byte offsets to NUL-terminated copies within the used prefix.
struct RustTextV4 {
    std::uint32_t length;
    std::uint8_t bytes[16384];
};

static_assert(sizeof(RustTextV4) == 16388);

extern "C" std::int32_t skyrim_compile_program_v4(std::uint32_t version, const RustProgramV2 *input,
                                                  RustOutputV2 *output,
                                                  std::uint32_t parameter_count,
                                                  std::uint8_t result_type, const RustTextV4 *text);

// Find and RFind carry a fourth operand for the starting index. V5 retains
// V4 buffer ownership and status codes. Arrays are host-owned i32 handles.
struct RustStepV5 {
    std::uint32_t opcode;
    std::uint32_t count;
    RustOperandV2 args[4];
};

struct RustProgramV5 {
    std::uint32_t slot_count;
    std::uint32_t step_count;
    std::uint8_t types[256];
    RustStepV5 steps[256];
};

static_assert(sizeof(RustStepV5) == 40);
static_assert(sizeof(RustProgramV5) == 10504);

extern "C" std::int32_t skyrim_compile_program_v5(std::uint32_t version, const RustProgramV5 *input,
                                                  RustOutputV2 *output,
                                                  std::uint32_t parameter_count,
                                                  std::uint8_t result_type, const RustTextV4 *text);

// V6 fits three fixed operands and up to 32 call arguments. Tag zero is
// the discarded destination. Mode 0 runs calls synchronously, mode 1
// suspends on each static or parent call. Buffers are borrowed as in V4.
struct RustStepV6 {
    std::uint32_t opcode;
    std::uint32_t count;
    RustOperandV2 args[35];
};

struct RustProgramV6 {
    std::uint32_t slot_count;
    std::uint32_t step_count;
    std::uint8_t types[256];
    RustStepV6 steps[256];
};

static_assert(sizeof(RustStepV6) == 288);
static_assert(sizeof(RustProgramV6) == 73992);

extern "C" std::int32_t skyrim_compile_program_v6(std::uint32_t version, const RustProgramV6 *input,
                                                  RustOutputV2 *output,
                                                  std::uint32_t parameter_count,
                                                  std::uint8_t result_type, const RustTextV4 *text,
                                                  std::uint8_t mode);

// V7 borrows one flag per instruction for resumable compilation. Only
// generic method, parent and static calls may set 1. Zero requests suspension.
// Tag 18 carries a receiver (0 self, >=2 member). Tag 19 (value 0) carries the
// Papyrus `None` literal value. Tags 21..25 carry member array indices by
// element type. Tags 31..35 carry scalar member variable indices (31 object,
// 32 string, 33 int, 34 float, 35 bool; 0 = read-only self object, 1 = ::State
// string, >= 2 = script fields). Object slots use 1 and object arrays use 11.
// Opcode 14 (CAST) takes a third Text operand carrying the target class name
// when casting between Object types.
struct RustCallPolicyV7 {
    std::uint8_t synchronous[256];
};

static_assert(sizeof(RustCallPolicyV7) == 256);

extern "C" std::int32_t
skyrim_compile_resumable_v7(std::uint32_t version, const RustProgramV6 *input, RustOutputV2 *output,
                            std::uint32_t parameter_count, std::uint8_t result_type,
                            const RustTextV4 *text, const RustCallPolicyV7 *policy);
