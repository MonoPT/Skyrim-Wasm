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
};

struct NativeCallQuery {
    bool is_static{false};
    bool is_parent{false};
    bool is_prop_get{false};
    bool is_prop_set{false};
    std::string_view class_name{};
    std::uint32_t member_index{0};
    bool receiver_is_self{false};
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

std::optional<ConstReturnValue> TryDecodeConstReturn(const PackedFunctionView &fn);

#ifdef SKYRIM_RUST_COMPILER
std::optional<std::vector<std::uint8_t>> TranslateRustScalar(const PackedFunctionView &fn);
#endif

// Translates an eligible scalar OpenPapyrus PackedInstructionStream into a standalone
// WASM module exporting `run(...)`. Returns std::nullopt if ineligible.
std::optional<std::vector<std::uint8_t>>
TranslatePackedFunction(const PackedFunctionView &fn, std::string *reject_reason = nullptr,
                        NativeCallFilter native_filter = nullptr,
                        void *native_filter_user_data = nullptr);

struct LatentPlan {
    std::vector<std::uint8_t> stage1_wasm; // run(params...) -> retained scalar
    std::vector<std::uint8_t> stage2_wasm; // run(retained scalar) -> return_raw_type
    std::uint64_t retained_raw_type{3};
    float wait_seconds{0.0f};
};

// Lowers a linear scalar function containing one `Utility.Wait(const_float)` call into two
// resumable WASM stages with one retained scalar local. Returns std::nullopt if ineligible.
std::optional<LatentPlan> TranslateLatentFunction(const PackedFunctionView &fn,
                                                  std::string *reject_reason = nullptr);

struct ResumablePlan {
    std::vector<std::uint8_t> wasm; // exports `run(state_ptr: i32) -> i32` (0=done, 1=suspended)
    std::uint32_t state_ptr{1028};
    std::uint32_t local_count{0};
    std::vector<std::uint64_t> var_raw_types;
};

#ifdef SKYRIM_RUST_COMPILER
// Generic method, parent and static calls suspend unless the host selects synchronous execution.
std::optional<ResumablePlan> TranslateRustResumable(const PackedFunctionView &fn,
                                                    NativeCallFilter native_filter = nullptr,
                                                    void *native_filter_user_data = nullptr);
#endif

// Translates a general function with arbitrary CFG and suspending calls (latent or
// Papyrus-to-Papyrus) into a resumable WASM state machine.
std::optional<ResumablePlan> TranslateResumableFunction(const PackedFunctionView &fn,
                                                        std::string *reject_reason = nullptr,
                                                        NativeCallFilter native_filter = nullptr,
                                                        void *native_filter_user_data = nullptr);

} // namespace skyrim_wasm::runtime
