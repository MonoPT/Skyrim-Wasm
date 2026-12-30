#include "../src/runtime/rust_bridge.h"
#include "../src/runtime/guest_call.h"
#include "../src/runtime/pex_translator.h"

#include <array>
#include <limits>

static int CheckArithmetic(std::uint8_t opcode, int expected) {
    using namespace skyrim_wasm::runtime;
    // Packed binary operation on local1, local0, -7 then RETURN local1. One bit per local.
    constexpr std::uint64_t local1 = 14;
    constexpr std::uint64_t local0 = 6;
    constexpr std::uint64_t negativeSeven = 3 | (45 << 3);
    const std::uint64_t stream = opcode | (local1 << 6) | (local0 << 10) | (negativeSeven << 14) |
                                 (26ULL << 23) | (local1 << 29);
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
    if (TranslateRustScalar(view) || guest.invoke(49) != expected) {
        return 3;
    }

    view.num_instruction_bits = 33;
    view.return_raw_type = 4;
    if (TranslateRustScalar(view)) {
        return 4;
    }

    return 0;
}

int main() {
    if (skyrim_compile_int_v1(1, 2, -7).status != 3) {
        return 1;
    }

    if (CheckArithmetic(1, 42) || CheckArithmetic(3, 56) || CheckArithmetic(5, -343)) {
        return 2;
    }

    return 0;
}
