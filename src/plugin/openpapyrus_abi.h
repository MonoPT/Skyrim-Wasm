#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "selection.h"

namespace skyrim_wasm {

// Monorepo fork of OpenPapyrus 1.1.2 (vendor/openpapyrus, static fmt/spdlog, latent-wait C ABI).
inline constexpr std::string_view kOpenPapyrusAe110Sha256 =
    "1b95a13f6dc350a4de1be8ab6a05e33743a218e55b6b72fbb456151a8feaf792";
inline constexpr std::uintptr_t kScriptFunctionCallRva = 0x2f300;
inline constexpr std::uintptr_t kScriptFunctionVtableCallSlotRva = 0x1029b0;
inline constexpr std::uintptr_t kAttemptFunctionReturnRva = 0x45280;
inline constexpr std::uintptr_t kObjectUnlockFromStackRva = 0x9de40;
inline constexpr std::uintptr_t kLoadGameRva = 0x49c30;
inline constexpr std::uintptr_t kDropAllRunningDataRva = 0x49fd0;
inline constexpr std::uintptr_t kVmVtableLoadGameSlotRva = 0x102cb8;
inline constexpr std::uintptr_t kVmVtableDropAllRunningDataSlotRva = 0x102ce0;
inline constexpr std::size_t kVmRunningStacksLockOffset = 0x9318;

inline constexpr std::uint64_t kRawTypeInt = 3;
inline constexpr std::uint64_t kRawTypeFloat = 4;
inline constexpr std::uint64_t kRawTypeBool = 5;
inline constexpr std::uint16_t kFunctionTypeNormal = 0;
inline constexpr std::uint32_t kCallResultCompleted = 0;
inline constexpr std::uint32_t kCallResultSetupForVM = 1;
inline constexpr std::uint32_t kCallResultInProgress = 2;
inline constexpr std::uint32_t kCallResultFailedAbort = 4;

struct VariableView {
    std::uint64_t raw_type;
    std::uint64_t raw_value;
};

static_assert(sizeof(VariableView) == 0x10);
static_assert(offsetof(VariableView, raw_type) == 0x00);
static_assert(offsetof(VariableView, raw_value) == 0x08);

struct ScriptObjectView {
    std::uint32_t flags;
    std::uint32_t pad_04;
    const void *type_info;
    const char *current_state;
    std::uint64_t owning_stack;
    std::uint64_t handle;
};

static_assert(offsetof(ScriptObjectView, handle) == 0x20);

struct StackFrameView {
    const void *parent;
    const StackFrameView *previous_frame;
    const void *owning_function;
    const void *owning_object_type;
    std::uint32_t instruction_pointer;
    std::uint32_t pad_24;
    VariableView self;
    std::uint32_t size;
    std::byte reserved_3c[0x04];
};

static_assert(sizeof(StackFrameView) == 0x40);
static_assert(offsetof(StackFrameView, previous_frame) == 0x08);
static_assert(offsetof(StackFrameView, self) == 0x28);
static_assert(offsetof(StackFrameView, size) == 0x38);

struct StackView {
    std::byte reserved_00[0x58];
    std::uint32_t frames;
    std::uint32_t pad_5c;
    const StackFrameView *top;
    std::uint32_t state;
    std::uint32_t freeze_state;
    VariableView return_value;
    std::uint32_t stack_id;
};

static_assert(offsetof(StackView, frames) == 0x58);
static_assert(offsetof(StackView, top) == 0x60);
static_assert(offsetof(StackView, state) == 0x68);
static_assert(offsetof(StackView, freeze_state) == 0x6c);
static_assert(offsetof(StackView, return_value) == 0x70);
static_assert(offsetof(StackView, stack_id) == 0x80);

struct DescEntryView {
    const char *name;
    std::uint64_t raw_type;
};

static_assert(sizeof(DescEntryView) == 0x10);
static_assert(offsetof(DescEntryView, raw_type) == 0x08);

struct ScriptFunctionView {
    const void *vtable;
    std::byte reserved_08[0x08];
    const char *name;
    const char *object_name;
    const char *state_name;
    std::uint64_t return_type;
    const DescEntryView *desc_entries;
    std::uint16_t parameter_count;
    std::uint16_t total_entries;
    std::byte reserved_3c[0x0c];
    std::uint32_t num_instruction_bits;
    std::uint16_t jump_target_bit_count;
    std::uint8_t local_var_bit_count;
    std::uint8_t member_var_bit_count;
    const std::uint64_t *instructions;
    std::uint16_t function_type;
    std::uint8_t is_static;
};

static_assert(offsetof(ScriptFunctionView, name) == 0x10);
static_assert(offsetof(ScriptFunctionView, object_name) == 0x18);
static_assert(offsetof(ScriptFunctionView, state_name) == 0x20);
static_assert(offsetof(ScriptFunctionView, return_type) == 0x28);
static_assert(offsetof(ScriptFunctionView, desc_entries) == 0x30);
static_assert(offsetof(ScriptFunctionView, parameter_count) == 0x38);
static_assert(offsetof(ScriptFunctionView, total_entries) == 0x3a);
static_assert(offsetof(ScriptFunctionView, num_instruction_bits) == 0x48);
static_assert(offsetof(ScriptFunctionView, jump_target_bit_count) == 0x4c);
static_assert(offsetof(ScriptFunctionView, local_var_bit_count) == 0x4e);
static_assert(offsetof(ScriptFunctionView, member_var_bit_count) == 0x4f);
static_assert(offsetof(ScriptFunctionView, instructions) == 0x50);
static_assert(offsetof(ScriptFunctionView, function_type) == 0x58);
static_assert(offsetof(ScriptFunctionView, is_static) == 0x5a);

constexpr std::string_view FixedStringView(const char *data) noexcept {
    if (data == nullptr) {
        return {};
    }

    return std::string_view{data};
}

constexpr CallMetadata ExtractCallMetadata(const ScriptFunctionView *function,
                                           const StackView *stack, bool from_tasklet) noexcept {
    if (function == nullptr) {
        return {};
    }

    const bool has_caller_frame = stack != nullptr && stack->frames >= 2 && stack->top != nullptr &&
                                  stack->top->previous_frame != nullptr;
    const bool returns_int =
        function->function_type == kFunctionTypeNormal && function->return_type == kRawTypeInt;

    return CallMetadata{
        FixedStringView(function->object_name),
        FixedStringView(function->state_name),
        FixedStringView(function->name),
        function->parameter_count,
        function->is_static != 0,
        returns_int,
        from_tasklet,
        has_caller_frame,
    };
}

} // namespace skyrim_wasm
