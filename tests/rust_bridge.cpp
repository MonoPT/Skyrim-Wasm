#include "../src/runtime/rust_bridge.h"
#include "../src/runtime/guest_call.h"
#include "../src/runtime/pex_translator.h"

#include <array>
#include <limits>

int main() {
    using namespace skyrim_wasm::runtime;
    // Packed IADD local1, local0, -7 then RETURN local1. One bit per local.
    constexpr std::uint64_t local1 = 14;
    constexpr std::uint64_t local0 = 6;
    constexpr std::uint64_t negativeSeven = 3 | (45 << 3);
    constexpr std::uint64_t stream =
        1 | (local1 << 6) | (local0 << 10) | (negativeSeven << 14) | (26ULL << 23) | (local1 << 29);
    const std::array<std::uint64_t, 2> types{3, 3};
    PackedFunctionView view{33, 8, 1, 0, &stream, 1, types};
    const auto rust = TranslateRustScalar(view);
    const auto reference = TranslatePackedFunction(view);

    if (!rust || !reference || skyrim_compile_add_v1(0, -7).status != 1) {
        return 1;
    }

    PreparedGuest guest(*rust);
    PreparedGuest original(*reference);

    for (int input : {0, 49, -10, std::numeric_limits<int>::min()}) {
        if (guest.invoke(input) != original.invoke(input)) {
            return 2;
        }
    }

    view.num_instruction_bits = 32;
    if (TranslateRustScalar(view) || guest.invoke(49) != 42) {
        return 3;
    }

    view.num_instruction_bits = 33;
    view.return_raw_type = 4;
    if (TranslateRustScalar(view)) {
        return 4;
    }

    return 0;
}
