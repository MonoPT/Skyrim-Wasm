#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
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
};

// Translates an eligible scalar OpenPapyrus PackedInstructionStream into a standalone
// WASM module exporting `run(...)`. Returns std::nullopt if ineligible.
std::optional<std::vector<std::uint8_t>>
TranslatePackedFunction(const PackedFunctionView &fn, std::string *reject_reason = nullptr);

} // namespace skyrim_wasm::runtime
