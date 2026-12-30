#include "../src/runtime/rust_bridge.h"
#include "../src/runtime/guest_call.h"
#include "../src/runtime/pex_translator.h"

#include <array>
#include <cstring>
#include <limits>
#include <memory>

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

    if (!rust || skyrim_compile_add_v1(0, -7).status != 1) {
        return 1;
    }

    PreparedGuest guest(*rust);

    for (int input : {0, 49, -10, std::numeric_limits<int>::min()}) {
        const auto u = static_cast<std::uint32_t>(input);
        const auto k = static_cast<std::uint32_t>(-7);
        const auto expected_val = static_cast<int>(opcode == 1   ? (u + k)
                                                   : opcode == 3 ? (u - k)
                                                                 : (u * k));
        if (guest.invoke(input) != expected_val) {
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

static bool CheckProgramBounds() {
    RustProgramV2 input{};
    RustOutputV2 output{};
    output.bytes[0] = 123;
    if (skyrim_compile_program_v2(1, &input, &output) != -2 ||
        skyrim_compile_program_v2(2, nullptr, &output) != -2 ||
        skyrim_compile_program_v2(2, &input, nullptr) != -2 ||
        skyrim_compile_program_v2(2, &input, &output) != -1) {
        return false;
    }

    input.slot_count = 1;
    input.types[0] = 3;
    input.step_count = 257;
    if (skyrim_compile_program_v2(2, &input, &output) != -1) {
        return false;
    }

    input.step_count = 1;
    input.steps[0].opcode = 26;
    input.steps[0].count = 4;
    if (skyrim_compile_program_v2(2, &input, &output) != -1) {
        return false;
    }

    input.steps[0].count = 1;
    input.steps[0].args[0] = {6, 1};
    return skyrim_compile_program_v2(2, &input, &output) == -1 && output.bytes[0] == 123;
}

static bool CheckTypedSignature() {
    RustProgramV2 input{};
    RustOutputV2 output{};
    output.bytes[0] = 123;
    input.slot_count = 1;
    input.types[0] = 4;
    input.step_count = 1;
    input.steps[0].opcode = 26;
    input.steps[0].count = 1;
    input.steps[0].args[0] = {6, 0};

    if (skyrim_compile_program_v3(2, &input, &output, 1, 4) != -2 ||
        skyrim_compile_program_v3(3, nullptr, &output, 1, 4) != -2 ||
        skyrim_compile_program_v3(3, &input, nullptr, 1, 4) != -2 ||
        skyrim_compile_program_v3(3, &input, &output, 2, 4) != -1 ||
        skyrim_compile_program_v3(3, &input, &output, 1, 3) != -1 ||
        skyrim_compile_program_v3(3, &input, &output, 1, 0) != -1 ||
        skyrim_compile_program_v2(2, &input, &output) != -1 || output.bytes[0] != 123) {
        return false;
    }

    return skyrim_compile_program_v3(3, &input, &output, 1, 4) > 0;
}

static bool CheckStringBounds() {
    RustProgramV2 input{};
    RustOutputV2 output{};
    RustTextV4 text{};
    output.bytes[0] = 123;
    input.step_count = 1;
    auto &step = input.steps[0];
    step.opcode = 26;
    step.count = 1;
    step.args[0] = {2, 0};
    const auto compile = [&]() {
        return skyrim_compile_program_v4(4, &input, &output, 0, 2, &text);
    };
    if (skyrim_compile_program_v4(3, &input, &output, 0, 2, &text) != -2 ||
        skyrim_compile_program_v4(4, &input, &output, 0, 2, nullptr) != -2 ||
        skyrim_compile_program_v3(3, &input, &output, 0, 2) != -1 || compile() != -1) {
        return false;
    }
    text.length = sizeof(text.bytes) + 1;
    if (compile() != -1) {
        return false;
    }
    text.length = 1;
    text.bytes[0] = 'x';
    if (compile() != -1) {
        return false;
    }
    text.length = 2;
    for (const auto offset : {-1, 1, 2}) {
        step.args[0].value = offset;
        if (compile() != -1) {
            return false;
        }
    }
    step.args[0].value = 0;
    return output.bytes[0] == 123 && compile() > 0;
}

static bool CheckArrayBounds() {
    RustProgramV5 input{};
    RustOutputV2 output{};
    RustTextV4 text{};
    output.bytes[0] = 123;
    input.slot_count = 1;
    input.types[0] = 13;
    input.step_count = 1;
    input.steps[0].opcode = 26;
    input.steps[0].count = 5;
    input.steps[0].args[0] = {6, 0};
    const auto compile = [&]() {
        return skyrim_compile_program_v5(5, &input, &output, 1, 13, &text);
    };
    if (skyrim_compile_program_v5(4, &input, &output, 1, 13, &text) != -2 ||
        skyrim_compile_program_v5(5, &input, &output, 1, 13, nullptr) != -2 || compile() != -1) {
        return false;
    }

    input.steps[0].count = 1;
    input.types[0] = 11;
    if (compile() != -1) {
        return false;
    }
    input.types[0] = 13;
    return output.bytes[0] == 123 && compile() > 0;
}

static bool CheckCallBounds() {
    RustProgramV6 input{};
    RustOutputV2 output{};
    RustTextV4 text{};
    output.bytes[0] = 123;
    input.step_count = 2;
    input.steps[0].opcode = 25;
    input.steps[0].count = 36;
    input.steps[1].opcode = 26;
    input.steps[1].count = 1;
    input.steps[1].args[0] = {3, 42};
    const auto compile = [&](std::uint8_t mode) {
        return skyrim_compile_program_v6(6, &input, &output, 0, 3, &text, mode);
    };
    if (compile(2) != -2 || compile(0) != -1 || compile(1) != -1) {
        return false;
    }
    input.steps[0].count = 3;
    input.steps[0].args[0] = {2, 0};
    input.steps[0].args[1] = {2, 0};
    text.length = 2;
    text.bytes[0] = 'X';
    RustCallPolicyV7 policy{};
    const auto mixed = [&]() {
        return skyrim_compile_resumable_v7(7, &input, &output, 0, 3, &text, &policy);
    };
    if (skyrim_compile_resumable_v7(6, &input, &output, 0, 3, &text, &policy) != -2 ||
        skyrim_compile_resumable_v7(7, &input, &output, 0, 3, &text, nullptr) != -2) {
        return false;
    }
    policy.synchronous[0] = 2;
    if (mixed() != -1) {
        return false;
    }
    policy.synchronous[0] = 1;
    for (const auto index : {1, 2, 255}) {
        policy.synchronous[index] = 1;
        if (mixed() != -1) {
            return false;
        }
        policy.synchronous[index] = 0;
    }
    return output.bytes[0] == 123 && mixed() > 0 && compile(0) > 0 && compile(1) > 0;
}

bool CheckScalarMembers() {
    auto input = std::make_unique<RustProgramV6>();
    auto output = std::make_unique<RustOutputV2>();
    auto text = std::make_unique<RustTextV4>();

    // Reject member indices < 2 and type mismatches.
    input->slot_count = 1;
    input->types[0] = 3;
    input->step_count = 2;
    input->steps[0] = {13, 2, {{33, 1}, {6, 0}}};
    input->steps[1] = {26, 1, {{33, 1}}};
    if (skyrim_compile_program_v6(6, input.get(), output.get(), 1, 3, text.get(), 0) != -1) {
        return false;
    }

    input->steps[0] = {13, 2, {{33, -1}, {6, 0}}};
    input->steps[1] = {26, 1, {{33, 2}}};
    if (skyrim_compile_program_v6(6, input.get(), output.get(), 1, 3, text.get(), 0) != -1) {
        return false;
    }

    // Int member write + read through PreparedGuest verifies guest_call.cpp arg order.
    input->steps[0] = {13, 2, {{33, 2}, {6, 0}}};
    input->steps[1] = {26, 1, {{33, 2}}};
    const auto int_len =
        skyrim_compile_program_v6(6, input.get(), output.get(), 1, 3, text.get(), 0);
    if (int_len <= 0) {
        return false;
    }

    struct MemberHost {
        std::uint32_t last_index{0};
        std::int32_t int_value{0};
        float float_value{0.0f};
    } host{};

    skyrim_wasm::runtime::PreparedGuest::HostCallbacks callbacks{};
    callbacks.user_data = &host;
    callbacks.write_member_i32 = [](void *user_data, std::uint32_t index,
                                    std::int32_t value) -> bool {
        auto *state = static_cast<MemberHost *>(user_data);
        state->last_index = index;
        state->int_value = value;
        return true;
    };
    callbacks.read_member_i32 = [](void *user_data, std::uint32_t index,
                                   std::int32_t *out) -> bool {
        const auto *state = static_cast<const MemberHost *>(user_data);
        if (index != 2) {
            return false;
        }
        *out = state->int_value;
        return true;
    };
    callbacks.write_member_f32 = [](void *user_data, std::uint32_t index, float value) -> bool {
        auto *state = static_cast<MemberHost *>(user_data);
        state->last_index = index;
        state->float_value = value;
        return true;
    };
    callbacks.read_member_f32 = [](void *user_data, std::uint32_t index, float *out) -> bool {
        const auto *state = static_cast<const MemberHost *>(user_data);
        if (index != 3) {
            return false;
        }
        *out = state->float_value;
        return true;
    };

    const skyrim_wasm::runtime::PreparedGuest int_guest(
        std::span<const std::uint8_t>(output->bytes, static_cast<std::size_t>(int_len)));
    const skyrim_wasm::runtime::PreparedGuest::ScalarValue int_arg{
        skyrim_wasm::runtime::PreparedGuest::ScalarKind::Int, 42};
    const auto int_result = int_guest.invokeScalarTimed(
        std::span(&int_arg, 1), skyrim_wasm::runtime::PreparedGuest::ScalarKind::Int, &callbacks);
    if (host.last_index != 2 || host.int_value != 42 || int_result.value.raw_bits != 42) {
        return false;
    }

    // Float member write + read verifies (f32, i32) Wasm import signature.
    input->types[0] = 4;
    input->steps[0] = {13, 2, {{34, 3}, {6, 0}}};
    input->steps[1] = {26, 1, {{34, 3}}};
    const auto float_len =
        skyrim_compile_program_v6(6, input.get(), output.get(), 1, 4, text.get(), 0);
    if (float_len <= 0) {
        return false;
    }

    const skyrim_wasm::runtime::PreparedGuest float_guest(
        std::span<const std::uint8_t>(output->bytes, static_cast<std::size_t>(float_len)));
    const float expected_float = 3.5f;
    std::uint32_t expected_bits = 0;
    std::memcpy(&expected_bits, &expected_float, sizeof(expected_bits));
    const skyrim_wasm::runtime::PreparedGuest::ScalarValue float_arg{
        skyrim_wasm::runtime::PreparedGuest::ScalarKind::Float, expected_bits};
    const auto float_result = float_guest.invokeScalarTimed(
        std::span(&float_arg, 1), skyrim_wasm::runtime::PreparedGuest::ScalarKind::Float,
        &callbacks);

    return host.last_index == 3 && host.float_value == expected_float &&
           float_result.value.raw_bits == expected_bits;
}

static bool CheckNoneSlotAndVoidReturn() {
    auto input = std::make_unique<RustProgramV6>();
    auto output = std::make_unique<RustOutputV2>();
    auto text = std::make_unique<RustTextV4>();

    // ::nonevar local (slot 0, type 0) used as call destination in a void function (result_type 0).
    input->slot_count = 1;
    input->types[0] = 0;
    input->step_count = 2;
    const char cls[] = "Utility";
    const char fn[] = "Wait";
    std::memcpy(text->bytes, cls, sizeof(cls));
    std::memcpy(text->bytes + sizeof(cls), fn, sizeof(fn));
    text->length = static_cast<std::uint32_t>(sizeof(cls) + sizeof(fn));

    input->steps[0].opcode = 25;
    input->steps[0].count = 4;
    input->steps[0].args[0] = {2, 0};
    input->steps[0].args[1] = {2, static_cast<std::int32_t>(sizeof(cls))};
    input->steps[0].args[2] = {6, 0};
    input->steps[0].args[3] = {4, 0x3dcccccd}; // 0.1f

    input->steps[1].opcode = 26;
    input->steps[1].count = 1;
    input->steps[1].args[0] = {0, 0};

    RustCallPolicyV7 policy{};
    const auto len =
        skyrim_compile_resumable_v7(7, input.get(), output.get(), 0, 0, text.get(), &policy);
    if (len <= 0) {
        return false;
    }

    // Parameter slot with type 0 must still be rejected.
    if (skyrim_compile_resumable_v7(7, input.get(), output.get(), 1, 0, text.get(), &policy) !=
        -1) {
        return false;
    }

    return true;
}

static bool CheckNullAndReservedMembers() {
    auto input = std::make_unique<RustProgramV6>();
    auto output = std::make_unique<RustOutputV2>();
    auto text = std::make_unique<RustTextV4>();

    // Tag 19 (Null) with value 0 is accepted for Object return; non-zero value is rejected.
    input->slot_count = 0;
    input->step_count = 1;
    input->steps[0] = {26, 1, {{19, 1}}};
    if (skyrim_compile_program_v6(6, input.get(), output.get(), 0, 1, text.get(), 0) != -1) {
        return false;
    }
    input->steps[0] = {26, 1, {{19, 0}}};
    if (skyrim_compile_program_v6(6, input.get(), output.get(), 0, 1, text.get(), 0) <= 0) {
        return false;
    }

    // mem(0) (self) is readable as Object, but writing to mem(0) is rejected.
    input->slot_count = 1;
    input->types[0] = 1;
    input->step_count = 2;
    input->steps[0] = {13, 2, {{31, 0}, {6, 0}}};
    input->steps[1] = {26, 1, {{6, 0}}};
    if (skyrim_compile_program_v6(6, input.get(), output.get(), 1, 1, text.get(), 0) != -1) {
        return false;
    }
    input->steps[0] = {13, 2, {{6, 0}, {31, 0}}};
    if (skyrim_compile_program_v6(6, input.get(), output.get(), 0, 1, text.get(), 0) <= 0) {
        return false;
    }

    // mem(1) (::State) accepts String read/write and rejects Int type at index 1.
    input->types[0] = 2;
    input->steps[0] = {13, 2, {{32, 1}, {6, 0}}};
    input->steps[1] = {26, 1, {{32, 1}}};
    if (skyrim_compile_program_v6(6, input.get(), output.get(), 1, 2, text.get(), 0) <= 0) {
        return false;
    }
    input->types[0] = 3;
    input->steps[0] = {13, 2, {{33, 1}, {6, 0}}};
    input->steps[1] = {26, 1, {{33, 1}}};
    return skyrim_compile_program_v6(6, input.get(), output.get(), 1, 3, text.get(), 0) == -1;
}

int main() {
    if (!CheckNullAndReservedMembers()) {
        return 10;
    }

    if (!CheckNoneSlotAndVoidReturn()) {
        return 9;
    }

    if (!CheckScalarMembers()) {
        return 8;
    }

    if (!CheckCallBounds()) {
        return 7;
    }

    if (!CheckArrayBounds()) {
        return 6;
    }

    if (!CheckStringBounds()) {
        return 5;
    }

    if (!CheckTypedSignature()) {
        return 4;
    }

    if (!CheckProgramBounds()) {
        return 3;
    }

    if (skyrim_compile_int_v1(1, 2, -7).status != 3) {
        return 1;
    }

    if (CheckArithmetic(1, 42) || CheckArithmetic(3, 56) || CheckArithmetic(5, -343)) {
        return 2;
    }

    return 0;
}
