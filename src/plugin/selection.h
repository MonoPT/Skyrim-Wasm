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

constexpr char ToLowerAscii(char ch) noexcept {
    if (ch >= 'A' && ch <= 'Z') {
        return static_cast<char>(ch - 'A' + 'a');
    }

    return ch;
}

constexpr bool EqualsIgnoreAsciiCase(std::string_view lhs, std::string_view rhs) noexcept {
    if (lhs.size() != rhs.size()) {
        return false;
    }

    for (std::size_t i = 0; i < lhs.size(); ++i) {
        if (ToLowerAscii(lhs[i]) != ToLowerAscii(rhs[i])) {
            return false;
        }
    }

    return true;
}

// The caller must resolve these fields from the actual callee and its stack.
// Papyrus identifiers in BSFixedString are interned case-insensitively.
constexpr bool SelectBaselineCall(bool verified_module, bool observation_enabled,
                                  const CallMetadata &call) noexcept {
    return verified_module && observation_enabled && call.from_tasklet && call.has_caller_frame &&
           EqualsIgnoreAsciiCase(call.script, "PhaseECaller") && call.state.empty() &&
           EqualsIgnoreAsciiCase(call.function, "Original") && call.global &&
           call.parameter_count == 0 && call.returns_int;
}

} // namespace skyrim_wasm
