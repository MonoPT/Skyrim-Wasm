#pragma once

#include <cstdint>
#include <string_view>

namespace skyrim_wasm {

struct CallMetadata {
    std::string_view script;
    std::string_view state;
    std::string_view function;
    std::uint32_t parameter_count;
    bool global;
    bool returns_int;
    bool from_tasklet;
    bool has_caller_frame;
};

// The caller must resolve these fields from the actual callee and its stack.
constexpr bool SelectBaselineCall(bool verified_module, bool observation_enabled,
                                  const CallMetadata &call) noexcept {
    return verified_module && observation_enabled && call.from_tasklet && call.has_caller_frame &&
           call.script == "PhaseECaller" && call.state.empty() && call.function == "Original" &&
           call.global && call.parameter_count == 0 && call.returns_int;
}

} // namespace skyrim_wasm
