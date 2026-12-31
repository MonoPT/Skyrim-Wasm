#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace skyrim_wasm::runtime {

struct PackedFunctionView {
    std::uint32_t num_instruction_bits;
    std::uint16_t jump_target_bit_count;
    std::uint8_t local_var_bit_count;
    std::uint8_t member_var_bit_count;
    const std::uint64_t *instructions;
    std::uint16_t param_count;
    std::span<const std::uint64_t> var_raw_types;
    std::uint64_t return_raw_type{3}; // Default kRawTypeInt (3) for 7-field callers.
    std::string_view object_name{};
    std::span<const std::uint64_t> member_raw_types{};
    std::span<const std::string_view> var_type_names{};
    std::span<const std::string_view> member_type_names{};
};

struct NativeCallQuery {
    bool is_static{false};
    bool is_parent{false};
    bool is_prop_get{false};
    bool is_prop_set{false};
    std::string_view class_name{};
    std::uint32_t member_index{0};
    bool receiver_is_self{false};
    bool receiver_is_local{false};
    std::string_view fn_name{};
};

using NativeCallFilter = bool (*)(void *user_data, const NativeCallQuery &query);

struct ConstReturnValue {
    std::uint64_t raw_type{0};
    std::int32_t int_value{0};
    std::uint32_t float_bits{0};
    bool bool_value{false};
    const char *string_value{nullptr};
    bool is_member{false};
    std::uint32_t member_index{0};
};

// Decodes a trivial single-RETURN constant or member getter directly from OpenPapyrus bytecode.
std::optional<ConstReturnValue> TryDecodeConstReturn(const PackedFunctionView &fn);

struct ResumablePlan {
    std::vector<std::uint8_t> wasm; // exports `run(state_ptr: i32) -> i32` (0=done, 1=suspended)
    std::uint32_t state_ptr{1028};
    std::uint32_t local_count{0};
    std::vector<std::uint64_t> var_raw_types;
    std::vector<std::uint32_t> step_bit_offsets;
    bool first_step_suspends{false};
};

// Decodes OpenPapyrus packed bytecode and compiles a direct scalar Wasm module via Rust.
// When `native_filter` is provided, calls rejected by the filter cause scalar compilation to
// return std::nullopt so the caller can compile a resumable state machine instead.
std::optional<std::vector<std::uint8_t>>
TranslateRustScalar(const PackedFunctionView &fn, NativeCallFilter native_filter = nullptr,
                    void *native_filter_user_data = nullptr, std::string *reject_reason = nullptr);

// Decodes OpenPapyrus packed bytecode and compiles a resumable Wasm state machine via Rust.
// Generic method, parent and static calls suspend unless `native_filter` selects synchronous mode.
std::optional<ResumablePlan> TranslateRustResumable(const PackedFunctionView &fn,
                                                    NativeCallFilter native_filter = nullptr,
                                                    void *native_filter_user_data = nullptr,
                                                    std::string *reject_reason = nullptr);

} // namespace skyrim_wasm::runtime
