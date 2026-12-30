#pragma once

#include <cstddef>
#include <cstdint>

// Returned by value. No pointers survive the call and no deallocator is needed.
// Status 0 is success, 1 is an ABI mismatch, 2 is an internal failure,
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

// Host metadata operand tags passed in RustOperandV8::kind:
//   0  (value 0)     : discarded call destination or void RETURN
//   2  (byte offset) : NUL-terminated string literal in RustProgramV8::text
//   3  (i32)         : Int literal (or jump target index for JMP/JMPT/JMPF)
//   4  (f32 bits)    : Float literal (IEEE 754 raw bits)
//   5  (0 or 1)      : Bool literal
//   6  (slot index)  : parameter or local slot
//  16  (SelfMethod)  : built-in read-only self method (CALLMETHOD)
//  17  (FNV-1a hash) : lowercase self property hash (PROPGET)
//  18  (0 or >= 2)   : object receiver (0 = self, >= 2 = script member index)
//  19  (value 0)     : Papyrus None literal value (distinct from tag 0 Discard)
//  21..=25 (index)   : script member array (21=Object[], 22=String[], 23=Int[], 24=Float[],
//                      25=Bool[]; index >= 2)
//  31..=35 (index)   : script member scalar (31=Object [index 0 = read-only self, >=2 fields],
//                      32=String [index 1 = ::State, >=2 fields], 33=Int, 34=Float, 35=Bool)
// Object -> Object CAST passes target class name as a 3rd tag-2 literal operand.
inline constexpr std::uint32_t kRustMethod = 16;
inline constexpr std::uint32_t kRustPropertyHash = 17;
enum class RustSelfMethod : std::int32_t {
    QuestStage = 1,
    StageDone = 2,
    QuestCompleted = 3,
    GlobalValue = 4,
    PositionZ = 5,
};

// Slice-based compiler ABI (V8). All input slices are borrowed only during the call.
// On return 0, `out_wasm` receives a Rust-owned buffer that must be released once via
// `skyrim_compile_buffer_free_v8`. On negative return, `out_wasm` is untouched:
//   -1 = unsupported / invalid program or hard safety limit exceeded
//   -2 = invalid ABI version, mode, reserved field, or null pointer
//   -3 = internal compiler error
struct RustOperandV8 {
    std::uint32_t kind;
    std::int32_t value;
};

struct RustStepV8 {
    std::uint32_t opcode;
    std::uint32_t arg_offset;
    std::uint32_t arg_count;
};

struct RustProgramV8 {
    const std::uint8_t *slot_types;
    const RustStepV8 *steps;
    const RustOperandV8 *args;
    const std::uint8_t *text;
    const std::uint8_t *sync_flags; // optional in mode 1 (length = step_count); null = suspend all
    std::uint32_t slot_count;
    std::uint32_t parameter_count;
    std::uint32_t step_count;
    std::uint32_t arg_count;
    std::uint32_t text_len;
    std::uint8_t result_type;
    std::uint8_t mode; // 0 = direct scalar, 1 = resumable
    std::uint16_t reserved;
};

struct RustCompileBuffer {
    std::uint8_t *ptr;
    std::size_t len;
    std::size_t cap;
};

static_assert(sizeof(RustOperandV8) == 8);
static_assert(sizeof(RustStepV8) == 12);
static_assert(sizeof(RustProgramV8) == 64);
static_assert(sizeof(RustCompileBuffer) == 24);

extern "C" std::int32_t skyrim_compile_program_v8(std::uint32_t version, const RustProgramV8 *input,
                                                  RustCompileBuffer *out_wasm);
extern "C" void skyrim_compile_buffer_free_v8(RustCompileBuffer buffer);
