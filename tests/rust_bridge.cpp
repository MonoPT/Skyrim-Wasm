#include "../src/runtime/rust_bridge.h"
#include "../src/runtime/guest_call.h"
#include "../src/runtime/pex_translator.h"

#include <array>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <vector>

namespace {

struct ScopedCompileBuffer {
    RustCompileBuffer buf{};

    ScopedCompileBuffer() = default;

    ~ScopedCompileBuffer() {
        skyrim_compile_buffer_free_v8(buf);
    }

    ScopedCompileBuffer(const ScopedCompileBuffer &) = delete;
    ScopedCompileBuffer &operator=(const ScopedCompileBuffer &) = delete;

    std::span<const std::uint8_t> bytes() const noexcept {
        return {buf.ptr, buf.len};
    }
};

RustProgramV8 MakeProgram(const std::vector<std::uint8_t> &slot_types,
                          const std::vector<RustStepV8> &steps,
                          const std::vector<RustOperandV8> &args,
                          const std::vector<std::uint8_t> &text, std::uint32_t param_count,
                          std::uint8_t result_type, std::uint8_t mode = 0,
                          const std::vector<std::uint8_t> *sync_flags = nullptr) {
    RustProgramV8 input{};
    input.slot_types = slot_types.empty() ? nullptr : slot_types.data();
    input.steps = steps.empty() ? nullptr : steps.data();
    input.args = args.empty() ? nullptr : args.data();
    input.text = text.empty() ? nullptr : text.data();
    input.sync_flags =
        (sync_flags != nullptr && !sync_flags->empty()) ? sync_flags->data() : nullptr;
    input.slot_count = static_cast<std::uint32_t>(slot_types.size());
    input.parameter_count = param_count;
    input.step_count = static_cast<std::uint32_t>(steps.size());
    input.arg_count = static_cast<std::uint32_t>(args.size());
    input.text_len = static_cast<std::uint32_t>(text.size());
    input.result_type = result_type;
    input.mode = mode;
    input.reserved = 0;
    return input;
}

int CheckArithmetic(std::uint8_t opcode, int expected) {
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

bool CheckAbiAndBounds() {
    RustProgramV8 empty{};
    RustCompileBuffer sentinel{};
    sentinel.len = 999;

    // Wrong version, null pointers, non-zero reserved, bad mode, sync_flags in mode 0.
    if (skyrim_compile_program_v8(7, &empty, &sentinel) != -2 ||
        skyrim_compile_program_v8(8, nullptr, &sentinel) != -2 ||
        skyrim_compile_program_v8(8, &empty, nullptr) != -2 || sentinel.len != 999) {
        return false;
    }

    RustProgramV8 bad = empty;
    bad.reserved = 1;
    if (skyrim_compile_program_v8(8, &bad, &sentinel) != -2) {
        return false;
    }
    bad = empty;
    bad.mode = 2;
    if (skyrim_compile_program_v8(8, &bad, &sentinel) != -2) {
        return false;
    }
    std::uint8_t dummy_flag = 0;
    bad = empty;
    bad.mode = 0;
    bad.sync_flags = &dummy_flag;
    if (skyrim_compile_program_v8(8, &bad, &sentinel) != -2) {
        return false;
    }

    // Null slice pointer with non-zero count must return -2.
    bad = empty;
    bad.slot_count = 1;
    if (skyrim_compile_program_v8(8, &bad, &sentinel) != -2) {
        return false;
    }
    bad = empty;
    bad.step_count = 1;
    if (skyrim_compile_program_v8(8, &bad, &sentinel) != -2) {
        return false;
    }
    bad = empty;
    bad.arg_count = 1;
    if (skyrim_compile_program_v8(8, &bad, &sentinel) != -2) {
        return false;
    }
    bad = empty;
    bad.text_len = 1;
    if (skyrim_compile_program_v8(8, &bad, &sentinel) != -2) {
        return false;
    }

    // Hard safety bounds (slots > 2048, steps > 16384, text > 28672) must return -1.
    std::uint8_t one_slot = 3;
    RustStepV8 one_step{26, 0, 1};
    RustOperandV8 one_arg{3, 0};
    bad = empty;
    bad.slot_types = &one_slot;
    bad.slot_count = 2049;
    if (skyrim_compile_program_v8(8, &bad, &sentinel) != -1) {
        return false;
    }
    bad = empty;
    bad.steps = &one_step;
    bad.step_count = 16385;
    if (skyrim_compile_program_v8(8, &bad, &sentinel) != -1) {
        return false;
    }
    bad = empty;
    bad.text = &one_slot;
    bad.text_len = 28673;
    if (skyrim_compile_program_v8(8, &bad, &sentinel) != -1) {
        return false;
    }

    // Out-of-bounds arg_offset / arg_count must return -1 without touching out buffer.
    const std::vector<std::uint8_t> slots{3};
    const std::vector<RustOperandV8> args{one_arg};
    const std::vector<RustStepV8> bad_slice_step{{26, 1, 1}};
    const auto bad_input = MakeProgram(slots, bad_slice_step, args, {}, 1, 3);
    if (skyrim_compile_program_v8(8, &bad_input, &sentinel) != -1 || sentinel.len != 999) {
        return false;
    }

    // Invalid parameter count, result mismatch, bad text offsets.
    const std::vector<std::uint8_t> float_slots{4};
    const std::vector<RustStepV8> ret_local{{26, 0, 1}};
    const std::vector<RustOperandV8> local0{{6, 0}};
    const auto bad_param = MakeProgram(float_slots, ret_local, local0, {}, 2, 4);
    const auto bad_ret = MakeProgram(float_slots, ret_local, local0, {}, 1, 3);
    if (skyrim_compile_program_v8(8, &bad_param, &sentinel) != -1 ||
        skyrim_compile_program_v8(8, &bad_ret, &sentinel) != -1) {
        return false;
    }

    // String text offset boundary checks.
    const std::vector<std::uint8_t> text{'x', 0};
    const std::vector<RustStepV8> ret_str{{26, 0, 1}};
    for (const auto offset : {-1, 1, 2}) {
        const std::vector<RustOperandV8> str_arg{{2, offset}};
        const auto prog = MakeProgram({}, ret_str, str_arg, text, 0, 2);
        if (skyrim_compile_program_v8(8, &prog, &sentinel) != -1) {
            return false;
        }
    }
    const std::vector<RustOperandV8> good_str{{2, 0}};
    const auto good_prog = MakeProgram({}, ret_str, good_str, text, 0, 2);
    ScopedCompileBuffer out;
    return skyrim_compile_program_v8(8, &good_prog, &out.buf) == 0 && out.buf.len > 0 &&
           sentinel.len == 999;
}

bool CheckCallPolicyAndSyncFlags() {
    const std::vector<std::uint8_t> text{'X', 0};
    const std::vector<RustStepV8> steps{
        {25, 0, 3},
        {26, 3, 1},
    };
    const std::vector<RustOperandV8> args{
        {2, 0},
        {2, 0},
        {0, 0},
        {3, 42},
    };

    RustCompileBuffer sentinel{};
    sentinel.len = 77;
    std::vector<std::uint8_t> bad_flags{2, 0};
    auto prog = MakeProgram({}, steps, args, text, 0, 3, 1, &bad_flags);
    if (skyrim_compile_program_v8(8, &prog, &sentinel) != -1) {
        return false;
    }
    bad_flags = {1, 1};
    prog = MakeProgram({}, steps, args, text, 0, 3, 1, &bad_flags);
    if (skyrim_compile_program_v8(8, &prog, &sentinel) != -1 || sentinel.len != 77) {
        return false;
    }

    const std::vector<std::uint8_t> good_flags{1, 0};
    const auto sync_prog = MakeProgram({}, steps, args, text, 0, 3, 0);
    const auto suspend_prog = MakeProgram({}, steps, args, text, 0, 3, 1);
    const auto mixed_prog = MakeProgram({}, steps, args, text, 0, 3, 1, &good_flags);
    ScopedCompileBuffer out_sync;
    ScopedCompileBuffer out_suspend;
    ScopedCompileBuffer out_mixed;
    return skyrim_compile_program_v8(8, &sync_prog, &out_sync.buf) == 0 &&
           skyrim_compile_program_v8(8, &suspend_prog, &out_suspend.buf) == 0 &&
           skyrim_compile_program_v8(8, &mixed_prog, &out_mixed.buf) == 0 && out_sync.buf.len > 0 &&
           out_suspend.buf.len > 0 && out_mixed.buf.len > 0;
}

bool CheckScalarMembers() {
    // Reject member index 1 for Int and negative indices.
    const std::vector<std::uint8_t> int_slots{3};
    const std::vector<RustStepV8> steps{{13, 0, 2}, {26, 2, 1}};
    {
        const std::vector<RustOperandV8> bad_idx1{{33, 1}, {6, 0}, {33, 1}};
        const auto prog = MakeProgram(int_slots, steps, bad_idx1, {}, 1, 3);
        RustCompileBuffer out{};
        if (skyrim_compile_program_v8(8, &prog, &out) != -1) {
            return false;
        }
    }
    {
        const std::vector<RustOperandV8> bad_neg{{33, -1}, {6, 0}, {33, 2}};
        const auto prog = MakeProgram(int_slots, steps, bad_neg, {}, 1, 3);
        RustCompileBuffer out{};
        if (skyrim_compile_program_v8(8, &prog, &out) != -1) {
            return false;
        }
    }

    // Int member write + read through PreparedGuest verifies arg order.
    const std::vector<RustOperandV8> int_args{{33, 2}, {6, 0}, {33, 2}};
    const auto int_prog = MakeProgram(int_slots, steps, int_args, {}, 1, 3);
    ScopedCompileBuffer int_buf;
    if (skyrim_compile_program_v8(8, &int_prog, &int_buf.buf) != 0) {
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

    const skyrim_wasm::runtime::PreparedGuest int_guest(int_buf.bytes());
    const skyrim_wasm::runtime::PreparedGuest::ScalarValue int_arg{
        skyrim_wasm::runtime::PreparedGuest::ScalarKind::Int, 42};
    const auto int_result = int_guest.invokeScalarTimed(
        std::span(&int_arg, 1), skyrim_wasm::runtime::PreparedGuest::ScalarKind::Int, &callbacks);
    if (host.last_index != 2 || host.int_value != 42 || int_result.value.raw_bits != 42) {
        return false;
    }

    // Float member write + read verifies (f32, i32) Wasm import signature.
    const std::vector<std::uint8_t> float_slots{4};
    const std::vector<RustOperandV8> float_args{{34, 3}, {6, 0}, {34, 3}};
    const auto float_prog = MakeProgram(float_slots, steps, float_args, {}, 1, 4);
    ScopedCompileBuffer float_buf;
    if (skyrim_compile_program_v8(8, &float_prog, &float_buf.buf) != 0) {
        return false;
    }

    const skyrim_wasm::runtime::PreparedGuest float_guest(float_buf.bytes());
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

bool CheckNoneSlotAndVoidReturn() {
    const std::vector<std::uint8_t> slots{0};
    const std::vector<std::uint8_t> text{'U', 't', 'i', 'l', 'i', 't', 'y',
                                         0,   'W', 'a', 'i', 't', 0};
    const std::vector<RustStepV8> steps{{25, 0, 4}, {26, 4, 1}};
    const std::vector<RustOperandV8> args{
        {2, 0}, {2, 8}, {6, 0}, {4, 0x3dcccccd}, {0, 0},
    };
    const std::vector<std::uint8_t> flags{0, 0};

    const auto good = MakeProgram(slots, steps, args, text, 0, 0, 1, &flags);
    ScopedCompileBuffer out;
    if (skyrim_compile_program_v8(8, &good, &out.buf) != 0 || out.buf.len == 0) {
        return false;
    }

    // Parameter slot with type 0 must still be rejected.
    const auto bad = MakeProgram(slots, steps, args, text, 1, 0, 1, &flags);
    RustCompileBuffer rejected{};
    return skyrim_compile_program_v8(8, &bad, &rejected) == -1;
}

bool CheckNullAndReservedMembers() {
    const std::vector<RustStepV8> ret_step{{26, 0, 1}};

    // Tag 19 (Null) with value 0 is accepted for Object return; non-zero value is rejected.
    {
        const std::vector<RustOperandV8> bad_null{{19, 1}};
        const auto prog = MakeProgram({}, ret_step, bad_null, {}, 0, 1);
        RustCompileBuffer out{};
        if (skyrim_compile_program_v8(8, &prog, &out) != -1) {
            return false;
        }
    }
    {
        const std::vector<RustOperandV8> good_null{{19, 0}};
        const auto prog = MakeProgram({}, ret_step, good_null, {}, 0, 1);
        ScopedCompileBuffer out;
        if (skyrim_compile_program_v8(8, &prog, &out.buf) != 0) {
            return false;
        }
    }

    const std::vector<RustStepV8> two_steps{{13, 0, 2}, {26, 2, 1}};

    // mem(0) (self) is readable as Object, but writing to mem(0) is rejected.
    {
        const std::vector<std::uint8_t> obj_slots{1};
        const std::vector<RustOperandV8> bad_write{{31, 0}, {6, 0}, {6, 0}};
        const auto bad = MakeProgram(obj_slots, two_steps, bad_write, {}, 1, 1);
        RustCompileBuffer rejected{};
        if (skyrim_compile_program_v8(8, &bad, &rejected) != -1) {
            return false;
        }

        const std::vector<RustOperandV8> good_read{{6, 0}, {31, 0}, {6, 0}};
        const auto good = MakeProgram(obj_slots, two_steps, good_read, {}, 0, 1);
        ScopedCompileBuffer out;
        if (skyrim_compile_program_v8(8, &good, &out.buf) != 0) {
            return false;
        }
    }

    // mem(1) (::State) accepts String read/write and rejects Int type at index 1.
    {
        const std::vector<std::uint8_t> str_slots{2};
        const std::vector<RustOperandV8> good_state{{32, 1}, {6, 0}, {32, 1}};
        const auto good = MakeProgram(str_slots, two_steps, good_state, {}, 1, 2);
        ScopedCompileBuffer out;
        if (skyrim_compile_program_v8(8, &good, &out.buf) != 0) {
            return false;
        }

        const std::vector<std::uint8_t> int_slots{3};
        const std::vector<RustOperandV8> bad_state{{33, 1}, {6, 0}, {33, 1}};
        const auto bad = MakeProgram(int_slots, two_steps, bad_state, {}, 1, 3);
        RustCompileBuffer rejected{};
        if (skyrim_compile_program_v8(8, &bad, &rejected) != -1) {
            return false;
        }
    }

    return true;
}

bool CheckLargeProgramsExceedLegacyCaps() {
    // Exceeds all legacy V6 caps simultaneously: 400 slots (>256), 5000 instructions (>256),
    // >32 KiB compiled Wasm output.
    const std::vector<std::uint8_t> slots(400, 3);
    std::vector<RustStepV8> steps;
    std::vector<RustOperandV8> args;
    steps.reserve(5001);
    args.reserve(15001);
    for (std::uint32_t i = 0; i < 5000; ++i) {
        const auto offset = static_cast<std::uint32_t>(args.size());
        args.push_back({6, 399});
        args.push_back({6, 399});
        args.push_back({3, 1});
        steps.push_back({1, offset, 3});
    }
    const auto ret_offset = static_cast<std::uint32_t>(args.size());
    args.push_back({6, 399});
    steps.push_back({26, ret_offset, 1});

    const auto prog = MakeProgram(slots, steps, args, {}, 1, 3, 0);
    ScopedCompileBuffer out;
    if (skyrim_compile_program_v8(8, &prog, &out.buf) != 0 || out.buf.len <= 32768) {
        return false;
    }

    const skyrim_wasm::runtime::PreparedGuest guest(out.bytes());
    return guest.invoke(0) == 5000;
}

} // namespace

int main() {
    if (!CheckLargeProgramsExceedLegacyCaps()) {
        return 11;
    }

    if (!CheckNullAndReservedMembers()) {
        return 10;
    }

    if (!CheckNoneSlotAndVoidReturn()) {
        return 9;
    }

    if (!CheckScalarMembers()) {
        return 8;
    }

    if (!CheckCallPolicyAndSyncFlags()) {
        return 7;
    }

    if (!CheckAbiAndBounds()) {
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
