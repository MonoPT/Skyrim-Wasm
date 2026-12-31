#include "../src/runtime/guest_call.h"
#include "../src/runtime/pex_translator.h"

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using skyrim_wasm::runtime::NativeCallQuery;
using skyrim_wasm::runtime::PackedFunctionView;
using skyrim_wasm::runtime::PreparedGuest;
using skyrim_wasm::runtime::TranslateRustResumable;
using skyrim_wasm::runtime::TranslateRustScalar;
using skyrim_wasm::runtime::TryDecodeConstReturn;

constexpr std::uint64_t kTypeNone = 0;
constexpr std::uint64_t kTypeObject = 1;
constexpr std::uint64_t kTypeString = 2;
constexpr std::uint64_t kTypeInt = 3;
constexpr std::uint64_t kTypeFloat = 4;
constexpr std::uint64_t kTypeBool = 5;
constexpr std::uint64_t kTypeStringArray = 12;
constexpr std::uint64_t kTypeIntArray = 13;

class BitWriter {
  public:
    std::uint32_t position() const noexcept {
        return bit_pos_;
    }

    void write_bits(std::uint32_t count, std::uint64_t value) {
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::uint32_t word_idx = bit_pos_ >> 6U;
            const std::uint32_t bit_off = bit_pos_ & 63U;
            if (word_idx >= words_.size()) {
                words_.push_back(0);
            }
            if ((value & (std::uint64_t{1} << i)) != 0) {
                words_[word_idx] |= (std::uint64_t{1} << bit_off);
            }
            ++bit_pos_;
        }
    }

    void patch_bits(std::uint32_t pos, std::uint32_t count, std::uint64_t value) {
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::uint32_t p = pos + i;
            const std::uint32_t word_idx = p >> 6U;
            const std::uint32_t bit_off = p & 63U;
            const std::uint64_t mask = std::uint64_t{1} << bit_off;
            if ((value & (std::uint64_t{1} << i)) != 0) {
                words_[word_idx] |= mask;
            } else {
                words_[word_idx] &= ~mask;
            }
        }
    }

    void write_opcode(std::uint8_t opcode) {
        write_bits(6, opcode);
    }

    void write_local(std::uint8_t local_bits, std::uint32_t index) {
        write_bits(3, 6);
        write_bits(local_bits, index);
    }

    void write_member(std::uint8_t member_bits, std::uint32_t index) {
        write_bits(3, 7);
        write_bits(member_bits, index);
    }

    void write_int(std::int32_t value) {
        write_bits(3, 3);
        const auto s = static_cast<std::uint32_t>(value);
        const std::uint32_t u = (s << 1U) ^ static_cast<std::uint32_t>(value >> 31);
        if (u <= 0x1FU) {
            write_bits(6, 0x20U | u);
        } else if (u <= 0x1FFFU) {
            write_bits(6, u & 0x1FU);
            write_bits(9, 0x100U | (u >> 5U));
        } else {
            write_bits(6, u & 0x1FU);
            write_bits(9, (u >> 5U) & 0xFFU);
            write_bits(19, u >> 13U);
        }
    }

    void write_float(float value) {
        write_bits(3, 4);
        write_bits(32, std::bit_cast<std::uint32_t>(value));
    }

    void write_bool(bool value) {
        write_bits(3, 5);
        write_bits(1, value ? 1U : 0U);
    }

    void write_string(const char *str) {
        // Packed BSFixedString pointers omit two low bits. Own a word-aligned copy per operand.
        const auto length = std::strlen(str) + 1;
        const auto words = (length + sizeof(std::uint32_t) - 1) / sizeof(std::uint32_t);
        auto storage = std::make_unique<std::uint32_t[]>(words);
        std::memcpy(storage.get(), str, length);
        const auto address = reinterpret_cast<std::uintptr_t>(storage.get());
        strings_.push_back(std::move(storage));

        write_bits(3, 2);
        write_bits(62, address >> 2U);
    }

    void write_none() {
        write_bits(3, 0);
    }

    const std::uint64_t *data() const noexcept {
        return words_.data();
    }

  private:
    std::vector<std::uint64_t> words_;
    std::vector<std::unique_ptr<std::uint32_t[]>> strings_;
    std::uint32_t bit_pos_{0};
};

bool Check(bool condition, const char *msg) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
    }
    return condition;
}

PreparedGuest::ScalarValue IntArg(std::int32_t v) {
    return PreparedGuest::ScalarValue{PreparedGuest::ScalarKind::Int,
                                      static_cast<std::uint32_t>(v)};
}

PreparedGuest::ScalarValue FloatArg(float v) {
    return PreparedGuest::ScalarValue{PreparedGuest::ScalarKind::Float,
                                      std::bit_cast<std::uint32_t>(v)};
}

PreparedGuest::ScalarValue BoolArg(bool v) {
    return PreparedGuest::ScalarValue{PreparedGuest::ScalarKind::Bool, v ? 1U : 0U};
}

PreparedGuest::ScalarValue StringArg(std::string s) {
    PreparedGuest::ScalarValue val{};
    val.kind = PreparedGuest::ScalarKind::String;
    val.str_value = std::move(s);
    return val;
}

bool TestAffineAndLargeInt() {
    // Int Run(Int x): tmp = x * 3; tmp = tmp + 100000; tmp = -tmp; return tmp
    BitWriter bw;
    bw.write_opcode(5); // IMUL
    bw.write_local(2, 1);
    bw.write_local(2, 0);
    bw.write_int(3);
    bw.write_opcode(1); // IADD
    bw.write_local(2, 1);
    bw.write_local(2, 1);
    bw.write_int(100000);
    bw.write_opcode(11); // INEG
    bw.write_local(2, 1);
    bw.write_local(2, 1);
    bw.write_opcode(26); // RETURN
    bw.write_local(2, 1);

    const std::array<std::uint64_t, 2> types{kTypeInt, kTypeInt};
    const auto wasm = TranslateRustScalar({bw.position(), 8, 2, 0, bw.data(), 1, types, kTypeInt});
    if (!Check(wasm.has_value(), "Affine function should translate")) {
        return false;
    }

    const PreparedGuest guest(*wasm);
    return Check(guest.invoke(10) == -100030 && guest.invoke(-1000) == -97000,
                 "Affine result mismatch");
}

bool TestSumLoop() {
    // Int Sum(Int n): acc = 0; i = 0; while (i < n) { acc += i; i += 1; } return acc
    BitWriter bw;
    bw.write_opcode(13);
    bw.write_local(3, 1);
    bw.write_int(0);
    bw.write_opcode(13);
    bw.write_local(3, 2);
    bw.write_int(0);

    const std::uint32_t loop_bit = bw.position();
    bw.write_opcode(16); // CMP_LT cond(3), i(2), n(0)
    bw.write_local(3, 3);
    bw.write_local(3, 2);
    bw.write_local(3, 0);
    bw.write_opcode(22); // JMPF cond(3) -> exit
    bw.write_local(3, 3);
    const std::uint32_t exit_patch = bw.position();
    bw.write_bits(10, 0);

    bw.write_opcode(1); // IADD acc(1), acc(1), i(2)
    bw.write_local(3, 1);
    bw.write_local(3, 1);
    bw.write_local(3, 2);
    bw.write_opcode(1); // IADD i(2), i(2), 1
    bw.write_local(3, 2);
    bw.write_local(3, 2);
    bw.write_int(1);
    bw.write_opcode(20); // JMP loop_bit
    bw.write_bits(10, loop_bit);

    bw.patch_bits(exit_patch, 10, bw.position());
    bw.write_opcode(26);
    bw.write_local(3, 1);

    const std::array<std::uint64_t, 4> types{kTypeInt, kTypeInt, kTypeInt, kTypeBool};
    const auto wasm = TranslateRustScalar({bw.position(), 10, 3, 0, bw.data(), 1, types, kTypeInt});
    if (!Check(wasm.has_value(), "SumLoop should translate")) {
        return false;
    }

    const PreparedGuest guest(*wasm);
    return Check(guest.invoke(0) == 0 && guest.invoke(10) == 45 && guest.invoke(100) == 4950,
                 "SumLoop result mismatch");
}

bool TestIntDivModAndWraparoundCmp() {
    // Verify zero-divisor guard and INT_MIN / -1 safety.
    BitWriter div_bw;
    div_bw.write_opcode(13); // ASSIGN dst(2), 77
    div_bw.write_local(2, 2);
    div_bw.write_int(77);
    div_bw.write_opcode(7); // IDIV dst(2), a(0), b(1)
    div_bw.write_local(2, 2);
    div_bw.write_local(2, 0);
    div_bw.write_local(2, 1);
    div_bw.write_opcode(26);
    div_bw.write_local(2, 2);

    const std::array<std::uint64_t, 3> div_types{kTypeInt, kTypeInt, kTypeInt};
    const auto div_wasm =
        TranslateRustScalar({div_bw.position(), 8, 2, 0, div_bw.data(), 2, div_types, kTypeInt});
    if (!Check(div_wasm.has_value(), "Int div should translate")) {
        return false;
    }
    const PreparedGuest div_guest(*div_wasm);
    const std::array<PreparedGuest::ScalarValue, 2> zero_div{IntArg(12), IntArg(0)};
    const auto zero_res = div_guest.invokeScalarTimed(zero_div, PreparedGuest::ScalarKind::Int);
    if (!Check(static_cast<std::int32_t>(zero_res.value.raw_bits) == 77,
               "Division by zero must leave destination untouched")) {
        return false;
    }
    const std::array<PreparedGuest::ScalarValue, 2> min_div{
        IntArg(std::numeric_limits<std::int32_t>::min()), IntArg(-1)};
    const auto min_res = div_guest.invokeScalarTimed(min_div, PreparedGuest::ScalarKind::Int);
    if (!Check(static_cast<std::int32_t>(min_res.value.raw_bits) ==
                   std::numeric_limits<std::int32_t>::min(),
               "INT_MIN / -1 must wrap without trapping")) {
        return false;
    }

    // Verify Skyrim/OpenPapyrus wrapping signed comparison semantics across INT_MAX / -1.
    auto compile_cmp = [](std::uint8_t opcode) {
        BitWriter bw;
        bw.write_opcode(opcode);
        bw.write_local(2, 2);
        bw.write_local(2, 0);
        bw.write_local(2, 1);
        bw.write_opcode(26);
        bw.write_local(2, 2);
        const std::array<std::uint64_t, 3> types{kTypeInt, kTypeInt, kTypeBool};
        return TranslateRustScalar({bw.position(), 8, 2, 0, bw.data(), 2, types, kTypeBool});
    };

    const auto wasm_lt = compile_cmp(16);
    const auto wasm_lte = compile_cmp(17);
    const auto wasm_gt = compile_cmp(18);
    const auto wasm_gte = compile_cmp(19);
    if (!Check(wasm_lt && wasm_lte && wasm_gt && wasm_gte, "Comparison ops should translate")) {
        return false;
    }

    const PreparedGuest g_lt(*wasm_lt);
    const PreparedGuest g_lte(*wasm_lte);
    const PreparedGuest g_gt(*wasm_gt);
    const PreparedGuest g_gte(*wasm_gte);

    const std::int32_t max_i32 = std::numeric_limits<std::int32_t>::max();
    const std::int32_t min_i32 = std::numeric_limits<std::int32_t>::min();
    const std::array<std::pair<std::int32_t, std::int32_t>, 9> cases{{
        {5, 10},
        {10, 5},
        {0, 0},
        {max_i32, max_i32},
        {min_i32, min_i32},
        {max_i32, -1},
        {-1, max_i32},
        {min_i32, 1},
        {1, min_i32},
    }};
    for (const auto &[a, b] : cases) {
        const std::array<PreparedGuest::ScalarValue, 2> args{IntArg(a), IntArg(b)};
        const auto diff = static_cast<std::int32_t>(static_cast<std::uint32_t>(a) -
                                                    static_cast<std::uint32_t>(b));
        const auto exp_lt = static_cast<std::uint32_t>(diff < 0 ? 1 : 0);
        const auto exp_lte = static_cast<std::uint32_t>(diff <= 0 ? 1 : 0);
        const auto exp_gt = static_cast<std::uint32_t>(diff > 0 ? 1 : 0);
        const auto exp_gte = static_cast<std::uint32_t>(diff >= 0 ? 1 : 0);

        if (!Check(g_lt.invokeScalarTimed(args, PreparedGuest::ScalarKind::Bool).value.raw_bits ==
                       exp_lt,
                   "CMP_LT wraparound mismatch") ||
            !Check(g_lte.invokeScalarTimed(args, PreparedGuest::ScalarKind::Bool).value.raw_bits ==
                       exp_lte,
                   "CMP_LTE wraparound mismatch") ||
            !Check(g_gt.invokeScalarTimed(args, PreparedGuest::ScalarKind::Bool).value.raw_bits ==
                       exp_gt,
                   "CMP_GT wraparound mismatch") ||
            !Check(g_gte.invokeScalarTimed(args, PreparedGuest::ScalarKind::Bool).value.raw_bits ==
                       exp_gte,
                   "CMP_GTE wraparound mismatch")) {
            return false;
        }
    }
    return true;
}

bool TestFloatAndCast() {
    // Float Run(Float x, Bool neg): f = x + 1.5; if (neg) f = -f; return f
    BitWriter bw;
    bw.write_opcode(2); // FADD f(2), x(0), 1.5
    bw.write_local(2, 2);
    bw.write_local(2, 0);
    bw.write_float(1.5f);
    bw.write_opcode(22); // JMPF neg(1) -> ret
    bw.write_local(2, 1);
    const std::uint32_t patch = bw.position();
    bw.write_bits(10, 0);
    bw.write_opcode(12); // FNEG f(2), f(2)
    bw.write_local(2, 2);
    bw.write_local(2, 2);
    bw.patch_bits(patch, 10, bw.position());
    bw.write_opcode(26);
    bw.write_local(2, 2);

    const std::array<std::uint64_t, 3> types{kTypeFloat, kTypeBool, kTypeFloat};
    const auto wasm =
        TranslateRustScalar({bw.position(), 10, 2, 0, bw.data(), 2, types, kTypeFloat});
    if (!Check(wasm.has_value(), "Float function should translate")) {
        return false;
    }

    const PreparedGuest guest(*wasm);
    const std::array<PreparedGuest::ScalarValue, 2> args_pos{FloatArg(2.25f), BoolArg(false)};
    const std::array<PreparedGuest::ScalarValue, 2> args_neg{FloatArg(2.25f), BoolArg(true)};
    const float r_pos = std::bit_cast<float>(
        guest.invokeScalarTimed(args_pos, PreparedGuest::ScalarKind::Float).value.raw_bits);
    const float r_neg = std::bit_cast<float>(
        guest.invokeScalarTimed(args_neg, PreparedGuest::ScalarKind::Float).value.raw_bits);
    return Check(std::fabs(r_pos - 3.75f) < 1e-5f && std::fabs(r_neg + 3.75f) < 1e-5f,
                 "Float arithmetic mismatch");
}

bool TestVoidReturnAndNoneLocal() {
    // Function with ::nonevar local (slot 0, type None) and implicit void return.
    BitWriter bw;
    bw.write_opcode(25); // CALLSTATIC "Utility", "Wait", ::nonevar(0), argc=1, 0.1f
    bw.write_bits(9, 1);
    bw.write_string("Utility");
    bw.write_string("Wait");
    bw.write_local(1, 0);
    bw.write_float(0.1f);
    // Implicit void RETURN is appended by DecodeInstructions.

    const std::array<std::uint64_t, 1> types{kTypeNone};
    const auto plan = TranslateRustResumable(
        {bw.position(), 8, 1, 0, bw.data(), 0, types, kTypeNone, "TestScript"});
    if (!Check(plan.has_value(), "Void function with ::nonevar local should translate")) {
        return false;
    }

    int suspend_count = 0;
    PreparedGuest::HostCallbacks cb{};
    cb.user_data = &suspend_count;
    cb.suspend_call = [](void *ud, bool is_static, std::int32_t, std::uint32_t, const char *cls_ptr,
                         size_t cls_len, const char *fn_ptr, size_t fn_len,
                         const PreparedGuest::NativeArg *args_ptr, size_t args_len,
                         PreparedGuest::ScalarKind ret_kind, std::int32_t dst_local) -> bool {
        *static_cast<int *>(ud) += 1;
        return is_static && std::string_view(cls_ptr, cls_len) == "Utility" &&
               std::string_view(fn_ptr, fn_len) == "Wait" && args_len == 1 && args_ptr != nullptr &&
               ret_kind == PreparedGuest::ScalarKind::None && dst_local == -1;
    };

    const PreparedGuest guest(plan->wasm);
    std::vector<std::uint8_t> mem;
    PreparedGuest::ScalarValue out{};
    const auto s0 = guest.invokeResumableStep(mem, plan->state_ptr, {}, -1, nullptr,
                                              PreparedGuest::ScalarKind::None, out, &cb);
    const auto s1 = guest.invokeResumableStep(mem, plan->state_ptr, {}, -1, nullptr,
                                              PreparedGuest::ScalarKind::None, out, &cb);
    return Check(s0 == 1 && s1 == 0 && suspend_count == 1, "Void resumable step failed");
}

bool TestStringsAndArrays() {
    // String Join(String s): out = s + "!"; return out
    BitWriter sbw;
    sbw.write_opcode(27); // STRCAT out(1), s(0), "!"
    sbw.write_local(2, 1);
    sbw.write_local(2, 0);
    sbw.write_string("!");
    sbw.write_opcode(26);
    sbw.write_local(2, 1);

    const std::array<std::uint64_t, 2> stypes{kTypeString, kTypeString};
    const auto swasm =
        TranslateRustScalar({sbw.position(), 8, 2, 0, sbw.data(), 1, stypes, kTypeString});
    if (!Check(swasm.has_value(), "String concat should translate")) {
        return false;
    }
    const PreparedGuest sguest(*swasm);
    const std::array<PreparedGuest::ScalarValue, 1> sargs{StringArg("Dragonborn")};
    const auto sres = sguest.invokeScalarTimed(sargs, PreparedGuest::ScalarKind::String);
    if (!Check(sres.value.str_value == "Dragonborn!", "String concat mismatch")) {
        return false;
    }

    // Int ArrayFind(Int[] arr, Int target): return arr.Find(target, 0)
    BitWriter abw;
    abw.write_opcode(34); // ARRAY_FINDELEMENT arr(0), out(2), target(1), 0
    abw.write_local(2, 0);
    abw.write_local(2, 2);
    abw.write_local(2, 1);
    abw.write_int(0);
    abw.write_opcode(26);
    abw.write_local(2, 2);

    const std::array<std::uint64_t, 3> atypes{kTypeIntArray, kTypeInt, kTypeInt};
    const auto awasm =
        TranslateRustScalar({abw.position(), 8, 2, 0, abw.data(), 2, atypes, kTypeInt});
    if (!Check(awasm.has_value(), "Array find should translate")) {
        return false;
    }

    const std::array<std::int32_t, 3> mock_arr{10, 42, 99};
    PreparedGuest::HostCallbacks cb{};
    cb.user_data = const_cast<std::int32_t *>(mock_arr.data());
    cb.array_find = [](void *ud, std::int32_t handle, PreparedGuest::ScalarKind kind,
                       std::uint32_t bits, std::int32_t start, bool reverse,
                       std::int32_t *out_idx) -> bool {
        if (handle != 1 || kind != PreparedGuest::ScalarKind::Int || reverse) {
            return false;
        }
        const auto *data = static_cast<const std::int32_t *>(ud);
        const auto needle = static_cast<std::int32_t>(bits);
        *out_idx = -1;
        for (std::int32_t i = start; i < 3; ++i) {
            if (data[i] == needle) {
                *out_idx = i;
                break;
            }
        }
        return true;
    };

    const PreparedGuest aguest(*awasm);
    const std::array<PreparedGuest::ScalarValue, 2> aargs{
        PreparedGuest::ScalarValue{PreparedGuest::ScalarKind::Array, 1}, IntArg(42)};
    const auto ares = aguest.invokeScalarTimed(aargs, PreparedGuest::ScalarKind::Int, &cb);
    return Check(static_cast<std::int32_t>(ares.value.raw_bits) == 1, "Array find index mismatch");
}

bool TestHostCallbacks() {
    // Module importing host_native_read ()->i32 and host_wait_ms (i32)->i32.
    constexpr std::array<std::uint8_t, 95> kModule = {
        0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0a, 0x02, 0x60, 0x00, 0x01,
        0x7f, 0x60, 0x01, 0x7f, 0x01, 0x7f, 0x02, 0x2b, 0x02, 0x03, 0x65, 0x6e, 0x76, 0x10,
        0x68, 0x6f, 0x73, 0x74, 0x5f, 0x6e, 0x61, 0x74, 0x69, 0x76, 0x65, 0x5f, 0x72, 0x65,
        0x61, 0x64, 0x00, 0x00, 0x03, 0x65, 0x6e, 0x76, 0x0c, 0x68, 0x6f, 0x73, 0x74, 0x5f,
        0x77, 0x61, 0x69, 0x74, 0x5f, 0x6d, 0x73, 0x00, 0x01, 0x03, 0x02, 0x01, 0x01, 0x07,
        0x07, 0x01, 0x03, 0x72, 0x75, 0x6e, 0x00, 0x02, 0x0a, 0x0f, 0x01, 0x0d, 0x00, 0x10,
        0x00, 0x41, 0x96, 0x01, 0x10, 0x01, 0x1a, 0x20, 0x00, 0x6a, 0x0b};

    struct State {
        std::int32_t waited_ms{0};
        bool cancel{false};
    } state{};

    PreparedGuest::HostCallbacks cb{};
    cb.user_data = &state;
    cb.native_read = [](void *, std::int32_t *out) -> bool {
        *out = 30;
        return true;
    };
    cb.wait_ms = [](void *ud, std::int32_t ms) -> bool {
        auto *s = static_cast<State *>(ud);
        s->waited_ms = ms;
        return !s->cancel;
    };

    const PreparedGuest guest(kModule);
    if (!Check(guest.invokeWithHost(12, cb) == 42 && state.waited_ms == 150,
               "invokeWithHost result or wait mismatch")) {
        return false;
    }

    state.cancel = true;
    bool trapped = false;
    try {
        (void)guest.invokeWithHost(12, cb);
    } catch (const std::exception &) {
        trapped = true;
    }
    return Check(trapped, "Cancelled wait_ms should trap");
}

bool TestMixedCallEligibility() {
    // Helper.Read() + Utility.Wait(0.5) + Parent.Read()
    BitWriter bw;
    bw.write_opcode(25);
    bw.write_bits(9, 0);
    bw.write_string("Helper");
    bw.write_string("Read");
    bw.write_local(1, 0);
    bw.write_opcode(25);
    bw.write_bits(9, 1);
    bw.write_string("Utility");
    bw.write_string("Wait");
    bw.write_none();
    bw.write_float(0.5f);
    bw.write_opcode(24);
    bw.write_bits(9, 0);
    bw.write_string("Read");
    bw.write_local(1, 1);
    bw.write_opcode(1);
    bw.write_local(1, 0);
    bw.write_local(1, 0);
    bw.write_local(1, 1);
    bw.write_opcode(26);
    bw.write_local(1, 0);

    const std::array<std::uint64_t, 2> types{kTypeInt, kTypeInt};
    const PackedFunctionView view{bw.position(), 8, 1, 0, bw.data(), 0, types, kTypeInt, "Child"};
    const auto filter = [](void *user, const skyrim_wasm::runtime::NativeCallQuery &query) {
        if (user == nullptr || query.fn_name != "Read") {
            return false;
        }
        return (query.is_static && !query.is_parent && !query.receiver_is_self &&
                query.class_name == "Helper") ||
               (query.is_parent && !query.is_static && query.receiver_is_self &&
                query.class_name == "Child");
    };

    std::string events;
    // Scalar translation must reject because Utility.Wait fails the sync filter.
    if (!Check(!TranslateRustScalar(view, filter, &events).has_value(),
               "Scalar translator must reject calls failing sync filter")) {
        return false;
    }

    const auto rust = TranslateRustResumable(view, filter, &events);
    if (!Check(rust.has_value(), "Mixed calls should translate via Rust resumable")) {
        return false;
    }

    PreparedGuest::HostCallbacks callbacks{};
    callbacks.user_data = &events;
    callbacks.call_native_static = [](void *user, const char *cls, size_t size, const char *name,
                                      size_t length, const PreparedGuest::NativeArg *, size_t,
                                      PreparedGuest::ScalarKind kind, std::uint32_t *result) {
        static_cast<std::string *>(user)->append("static");
        *result = 35;
        return std::string_view(cls, size) == "Helper" &&
               std::string_view(name, length) == "Read" && kind == PreparedGuest::ScalarKind::Int;
    };
    callbacks.suspend_call = [](void *user, bool is_static, std::int32_t, std::uint32_t,
                                const char *cls, std::size_t size, const char *name,
                                std::size_t length, const PreparedGuest::NativeArg *args_ptr,
                                std::size_t args_len, PreparedGuest::ScalarKind kind,
                                std::int32_t dst) {
        static_cast<std::string *>(user)->append("/wait");
        return is_static && std::string_view(cls, size) == "Utility" &&
               std::string_view(name, length) == "Wait" &&
               kind == PreparedGuest::ScalarKind::None && dst == -1 && args_len == 1 &&
               args_ptr != nullptr && args_ptr[0].raw_bits == 0x3f000000;
    };
    callbacks.call_native_method = [](void *user, std::int32_t receiver, std::uint32_t,
                                      const char *name, size_t length,
                                      const PreparedGuest::NativeArg *, size_t,
                                      PreparedGuest::ScalarKind kind, std::uint32_t *result) {
        static_cast<std::string *>(user)->append("/parent");
        *result = 7;
        return receiver == 2 && std::string_view(name, length) == "Read" &&
               kind == PreparedGuest::ScalarKind::Int;
    };

    const PreparedGuest guest(rust->wasm);
    PreparedGuest::ScalarValue result{};
    std::vector<std::uint8_t> snapshot;
    const auto step = [&]() {
        return guest.invokeResumableStep(snapshot, rust->state_ptr, {}, -1, nullptr,
                                         PreparedGuest::ScalarKind::Int, result, &callbacks);
    };
    return Check(step() == 1 && events == "static/wait", "Unexpected mixed suspension order") &&
           Check(step() == 0 && result.raw_bits == 42 && events == "static/wait/parent",
                 "Mixed resume replayed or skipped a call");
}

bool TestResumableLoop() {
    struct SuspendState {
        bool active{false};
        std::string fn_name;
        std::int32_t arg0{0};
        std::int32_t dst_local{-1};
    } st{};

    PreparedGuest::HostCallbacks cb{};
    cb.user_data = &st;
    cb.suspend_call = [](void *ud, bool, std::int32_t, std::uint32_t, const char *, std::size_t,
                         const char *fn_ptr, std::size_t fn_len,
                         const PreparedGuest::NativeArg *args_ptr, std::size_t args_len,
                         PreparedGuest::ScalarKind, std::int32_t dst_local) -> bool {
        auto *s = static_cast<SuspendState *>(ud);
        s->active = true;
        s->fn_name.assign(fn_ptr, fn_len);
        s->arg0 = (args_len == 0 || args_ptr == nullptr)
                      ? 0
                      : static_cast<std::int32_t>(args_ptr[0].raw_bits);
        s->dst_local = dst_local;
        return true;
    };

    BitWriter bw;
    bw.write_opcode(13);
    bw.write_local(3, 1);
    bw.write_int(0);
    bw.write_opcode(13);
    bw.write_local(3, 2);
    bw.write_int(0);

    const std::uint32_t loop_bit = bw.position();
    bw.write_opcode(16);
    bw.write_local(3, 3);
    bw.write_local(3, 2);
    bw.write_local(3, 0);
    bw.write_opcode(22);
    bw.write_local(3, 3);
    const std::uint32_t exit_patch = bw.position();
    bw.write_bits(10, 0);
    bw.write_opcode(25);
    bw.write_bits(9, 1);
    bw.write_string("Helper");
    bw.write_string("Compute");
    bw.write_local(3, 4);
    bw.write_local(3, 2);
    bw.write_opcode(1);
    bw.write_local(3, 1);
    bw.write_local(3, 1);
    bw.write_local(3, 4);
    bw.write_opcode(1);
    bw.write_local(3, 2);
    bw.write_local(3, 2);
    bw.write_int(1);
    bw.write_opcode(20);
    bw.write_bits(10, loop_bit);

    bw.patch_bits(exit_patch, 10, bw.position());
    bw.write_opcode(26);
    bw.write_local(3, 1);

    const std::array<std::uint64_t, 5> types{kTypeInt, kTypeInt, kTypeInt, kTypeBool, kTypeInt};
    const auto plan =
        TranslateRustResumable({bw.position(), 10, 3, 0, bw.data(), 1, types, kTypeInt});
    if (!Check(plan.has_value(), "Resumable loop should translate")) {
        return false;
    }

    const PreparedGuest guest(plan->wasm);
    std::vector<std::uint8_t> mem;
    const PreparedGuest::ScalarValue init_arg = IntArg(2);
    PreparedGuest::ScalarValue out_ret{};

    int32_t status = guest.invokeResumableStep(mem, plan->state_ptr, {&init_arg, 1}, -1, nullptr,
                                               PreparedGuest::ScalarKind::Int, out_ret, &cb);
    if (!Check(status == 1 && st.dst_local == 4 && st.active && st.fn_name == "Compute" &&
                   st.arg0 == 0,
               "Resumable step 0 mismatch")) {
        return false;
    }

    st.active = false;
    const PreparedGuest::ScalarValue r0 = IntArg(10);
    status = guest.invokeResumableStep(mem, plan->state_ptr, {}, st.dst_local, &r0,
                                       PreparedGuest::ScalarKind::Int, out_ret, &cb);
    if (!Check(status == 1 && st.dst_local == 4 && st.active && st.fn_name == "Compute" &&
                   st.arg0 == 1,
               "Resumable step 1 mismatch")) {
        return false;
    }

    st.active = false;
    const PreparedGuest::ScalarValue r1 = IntArg(20);
    status = guest.invokeResumableStep(mem, plan->state_ptr, {}, st.dst_local, &r1,
                                       PreparedGuest::ScalarKind::Int, out_ret, &cb);
    return Check(status == 0 && !st.active && static_cast<std::int32_t>(out_ret.raw_bits) == 30,
                 "Resumable completion mismatch");
}

bool TestConstReturnAndRejections() {
    BitWriter bw;
    bw.write_opcode(26);
    bw.write_int(12345);
    const std::array<std::uint64_t, 0> empty_types{};
    const auto decoded =
        TryDecodeConstReturn({bw.position(), 8, 1, 0, bw.data(), 0, empty_types, kTypeInt});
    if (!Check(decoded.has_value() && !decoded->is_member && decoded->raw_type == kTypeInt &&
                   decoded->int_value == 12345,
               "TryDecodeConstReturn int failed")) {
        return false;
    }

    BitWriter mbw;
    mbw.write_opcode(26);
    mbw.write_member(4, 3);
    const auto mdecoded =
        TryDecodeConstReturn({mbw.position(), 8, 1, 4, mbw.data(), 0, empty_types, kTypeObject});
    if (!Check(mdecoded.has_value() && mdecoded->is_member && mdecoded->member_index == 3,
               "TryDecodeConstReturn member failed")) {
        return false;
    }

    // Truncated stream and invalid opcode must be rejected cleanly.
    std::string reason;
    const std::uint64_t bad_op = 63;
    const auto bad = TranslateRustScalar({6, 8, 1, 0, &bad_op, 0, empty_types, kTypeInt}, nullptr,
                                         nullptr, &reason);
    return Check(!bad.has_value() && !reason.empty(), "Bad opcode should be rejected with reason");
}

bool TestPhase1OpcodeParity() {
    // 1. Object -> Object CAST with var_type_names, plus rejection when type name is missing.
    {
        BitWriter bw;
        bw.write_opcode(14); // CAST dst(1), src(0)
        bw.write_local(2, 1);
        bw.write_local(2, 0);
        bw.write_opcode(26);
        bw.write_local(2, 1);

        const std::array<std::uint64_t, 2> types{kTypeObject, kTypeObject};
        std::string reason;
        const auto missing = TranslateRustScalar(
            {bw.position(), 8, 2, 0, bw.data(), 1, types, kTypeObject}, nullptr, nullptr, &reason);
        if (!Check(!missing.has_value(), "Object cast without target type name must be rejected")) {
            return false;
        }

        const std::array<std::string_view, 2> type_names{"Form", "Actor"};
        const auto wasm = TranslateRustScalar({bw.position(),
                                               8,
                                               2,
                                               0,
                                               bw.data(),
                                               1,
                                               types,
                                               kTypeObject,
                                               "TestScript",
                                               {},
                                               type_names});
        if (!Check(wasm.has_value(), "Object cast with var_type_names should translate")) {
            return false;
        }
        PreparedGuest::HostCallbacks cb{};
        cb.obj_cast = [](void *, std::int32_t handle, const char *type_ptr, size_t type_len,
                         std::int32_t *out_handle) -> bool {
            *out_handle = (handle == 5 && std::string_view(type_ptr, type_len) == "Actor") ? 9 : 0;
            return true;
        };
        const PreparedGuest guest(*wasm);
        const std::array<PreparedGuest::ScalarValue, 1> ok_args{
            PreparedGuest::ScalarValue{PreparedGuest::ScalarKind::Object, 5}};
        const auto ok_res =
            guest.invokeScalarTimed(ok_args, PreparedGuest::ScalarKind::Object, &cb);
        if (!Check(ok_res.value.raw_bits == 9, "Object cast result mismatch")) {
            return false;
        }
    }

    // 2. String -> Int cast and Int/None -> String cast through packed bytecode.
    {
        BitWriter bw;
        bw.write_opcode(14); // CAST int_out(1), str_in(0)
        bw.write_local(2, 1);
        bw.write_local(2, 0);
        bw.write_opcode(14); // CAST str_out(2), int_out(1)
        bw.write_local(2, 2);
        bw.write_local(2, 1);
        bw.write_opcode(26);
        bw.write_local(2, 2);

        const std::array<std::uint64_t, 3> types{kTypeString, kTypeInt, kTypeString};
        const auto wasm =
            TranslateRustScalar({bw.position(), 8, 2, 0, bw.data(), 1, types, kTypeString});
        if (!Check(wasm.has_value(), "String <-> Int casts should translate")) {
            return false;
        }
        const PreparedGuest guest(*wasm);
        const std::array<PreparedGuest::ScalarValue, 1> args{StringArg(" -123tail")};
        const auto res = guest.invokeScalarTimed(args, PreparedGuest::ScalarKind::String);
        if (!Check(res.value.str_value == "-123", "String <-> Int cast round-trip mismatch")) {
            return false;
        }
    }

    // 3. None literal in ASSIGN, CMP_EQ, and non-void RETURN.
    {
        BitWriter bw;
        bw.write_opcode(13); // ASSIGN loc(0), None
        bw.write_local(2, 0);
        bw.write_none();
        bw.write_opcode(15); // CMP_EQ cond(1), loc(0), None
        bw.write_local(2, 1);
        bw.write_local(2, 0);
        bw.write_none();
        bw.write_opcode(22); // JMPF cond(1) -> ret_none
        bw.write_local(2, 1);
        const std::uint32_t patch = bw.position();
        bw.write_bits(8, 0);
        bw.write_opcode(26); // RETURN None (Object)
        bw.write_none();
        bw.patch_bits(patch, 8, bw.position());
        bw.write_opcode(26);
        bw.write_local(2, 0);

        const std::array<std::uint64_t, 2> types{kTypeObject, kTypeBool};
        const auto wasm =
            TranslateRustScalar({bw.position(), 8, 2, 0, bw.data(), 0, types, kTypeObject});
        if (!Check(wasm.has_value(), "None literal ASSIGN/CMP_EQ/RETURN should translate")) {
            return false;
        }
        const PreparedGuest guest(*wasm);
        const auto res = guest.invokeScalarTimed({}, PreparedGuest::ScalarKind::Object);
        if (!Check(res.value.raw_bits == 0, "None Object return should be 0")) {
            return false;
        }
    }

    // 4. mem(0) (self) read and mem(1) (::State) read/write.
    {
        BitWriter bw;
        bw.write_opcode(13); // ASSIGN self_loc(0), mem(0)
        bw.write_local(2, 0);
        bw.write_member(2, 0);
        bw.write_opcode(13); // ASSIGN mem(1), "Active"
        bw.write_member(2, 1);
        bw.write_string("Active");
        bw.write_opcode(13); // ASSIGN state_loc(1), mem(1)
        bw.write_local(2, 1);
        bw.write_member(2, 1);
        bw.write_opcode(26);
        bw.write_local(2, 1);

        const std::array<std::uint64_t, 2> types{kTypeObject, kTypeString};
        const auto wasm =
            TranslateRustScalar({bw.position(), 8, 2, 2, bw.data(), 0, types, kTypeString});
        if (!Check(wasm.has_value(), "mem(0) read and mem(1) read/write should translate")) {
            return false;
        }

        struct HostState {
            bool saw_self{false};
            std::string state;
        } hs{};

        PreparedGuest::HostCallbacks cb{};
        cb.user_data = &hs;
        cb.read_member_obj = [](void *ud, std::uint32_t idx, std::int32_t *out) -> bool {
            if (idx != 0) {
                return false;
            }
            static_cast<HostState *>(ud)->saw_self = true;
            *out = 42;
            return true;
        };
        cb.write_member_str = [](void *ud, std::uint32_t idx, const char *p, size_t n) -> bool {
            if (idx != 1) {
                return false;
            }
            static_cast<HostState *>(ud)->state.assign(p, n);
            return true;
        };
        cb.read_member_str = [](void *ud, std::uint32_t idx, char *buf, size_t cap,
                                size_t *len) -> bool {
            if (idx != 1) {
                return false;
            }
            const auto &s = static_cast<const HostState *>(ud)->state;
            if (s.size() > cap) {
                return false;
            }
            std::memcpy(buf, s.data(), s.size());
            *len = s.size();
            return true;
        };
        const PreparedGuest guest(*wasm);
        const auto res = guest.invokeScalarTimed({}, PreparedGuest::ScalarKind::String, &cb);
        if (!Check(hs.saw_self && res.value.str_value == "Active", "mem(0)/mem(1) mismatch")) {
            return false;
        }
    }

    // 5. Array CMP_EQ invokes array_eq callback.
    {
        BitWriter bw;
        bw.write_opcode(15); // CMP_EQ cond(2), a(0), b(1)
        bw.write_local(2, 2);
        bw.write_local(2, 0);
        bw.write_local(2, 1);
        bw.write_opcode(26);
        bw.write_local(2, 2);

        const std::array<std::uint64_t, 3> types{kTypeIntArray, kTypeIntArray, kTypeBool};
        const auto wasm =
            TranslateRustScalar({bw.position(), 8, 2, 0, bw.data(), 2, types, kTypeBool});
        if (!Check(wasm.has_value(), "Array CMP_EQ should translate")) {
            return false;
        }
        PreparedGuest::HostCallbacks cb{};
        cb.array_eq = [](void *, std::int32_t lhs, std::int32_t rhs, bool *out_eq) -> bool {
            *out_eq = (lhs == 10 && rhs == 20);
            return true;
        };
        const PreparedGuest guest(*wasm);
        const std::array<PreparedGuest::ScalarValue, 2> args{
            PreparedGuest::ScalarValue{PreparedGuest::ScalarKind::Array, 10},
            PreparedGuest::ScalarValue{PreparedGuest::ScalarKind::Array, 20},
        };
        const auto res = guest.invokeScalarTimed(args, PreparedGuest::ScalarKind::Bool, &cb);
        if (!Check(res.value.raw_bits == 1, "Array CMP_EQ mismatch")) {
            return false;
        }
    }

    return true;
}

bool TestLargePackedFunctions() {
    // 320-slot, 350-instruction packed loop exceeds both legacy 256-slot and 256-instruction caps.
    BitWriter bw;
    constexpr std::uint8_t kLocalBits = 9;
    constexpr std::uint16_t kJumpBits = 16;
    const std::uint32_t loop_bit = bw.position();
    bw.write_opcode(16); // CMP_LT cond(1), i(2), n(0)
    bw.write_local(kLocalBits, 1);
    bw.write_local(kLocalBits, 2);
    bw.write_local(kLocalBits, 0);
    bw.write_opcode(22); // JMPF cond(1) -> exit
    bw.write_local(kLocalBits, 1);
    const std::uint32_t exit_patch = bw.position();
    bw.write_bits(kJumpBits, 0);

    for (int k = 0; k < 340; ++k) {
        bw.write_opcode(1); // IADD acc(319), acc(319), 1
        bw.write_local(kLocalBits, 319);
        bw.write_local(kLocalBits, 319);
        bw.write_int(1);
    }
    bw.write_opcode(1); // IADD i(2), i(2), 1
    bw.write_local(kLocalBits, 2);
    bw.write_local(kLocalBits, 2);
    bw.write_int(1);
    bw.write_opcode(20); // JMP loop_bit
    bw.write_bits(kJumpBits, loop_bit);

    bw.patch_bits(exit_patch, kJumpBits, bw.position());
    bw.write_opcode(26);
    bw.write_local(kLocalBits, 319);

    std::vector<std::uint64_t> types(320, kTypeInt);
    types[1] = kTypeBool;
    const auto wasm = TranslateRustScalar(
        {bw.position(), kJumpBits, kLocalBits, 0, bw.data(), 1, types, kTypeInt});
    if (!Check(wasm.has_value(), "320-slot 345-instruction packed loop should translate")) {
        return false;
    }
    const PreparedGuest guest(*wasm);
    return Check(guest.invoke(0) == 0 && guest.invoke(4) == 1360,
                 "Large packed loop result mismatch");
}

bool TestFullPackedOpcodeCoverage() {
    // 1. NOP (0), IMOD (9) zero-guard & INT_MIN % -1, INEG (11) INT_MIN wrap, JMPT (21).
    {
        BitWriter bw;
        bw.write_opcode(0);  // NOP
        bw.write_opcode(13); // ASSIGN out(2), 55
        bw.write_local(2, 2);
        bw.write_int(55);
        bw.write_opcode(9); // IMOD out(2), a(0), b(1)
        bw.write_local(2, 2);
        bw.write_local(2, 0);
        bw.write_local(2, 1);
        bw.write_opcode(11); // INEG out(2), out(2)
        bw.write_local(2, 2);
        bw.write_local(2, 2);
        bw.write_opcode(21); // JMPT out(2) -> ret_out
        bw.write_local(2, 2);
        const std::uint32_t patch = bw.position();
        bw.write_bits(8, 0);
        bw.write_opcode(26); // RETURN 777 when out == 0
        bw.write_int(777);
        bw.patch_bits(patch, 8, bw.position());
        bw.write_opcode(26);
        bw.write_local(2, 2);

        const std::array<std::uint64_t, 3> types{kTypeInt, kTypeInt, kTypeInt};
        const auto wasm =
            TranslateRustScalar({bw.position(), 8, 2, 0, bw.data(), 2, types, kTypeInt});
        if (!Check(wasm.has_value(), "NOP/IMOD/INEG/JMPT packed stream should translate")) {
            return false;
        }
        const PreparedGuest guest(*wasm);
        // b == 0 leaves 55, INEG -> -55 (truthy -> JMPT taken -> returns -55).
        const std::array<PreparedGuest::ScalarValue, 2> div0{IntArg(12), IntArg(0)};
        if (!Check(
                static_cast<std::int32_t>(
                    guest.invokeScalarTimed(div0, PreparedGuest::ScalarKind::Int).value.raw_bits) ==
                    -55,
                "Packed IMOD by 0 / INEG / JMPT mismatch")) {
            return false;
        }
        // INT_MIN % -1 == 0 -> INEG 0 == 0 -> JMPT not taken -> returns 777.
        const std::array<PreparedGuest::ScalarValue, 2> min_rem{
            IntArg(std::numeric_limits<std::int32_t>::min()), IntArg(-1)};
        if (!Check(static_cast<std::int32_t>(
                       guest.invokeScalarTimed(min_rem, PreparedGuest::ScalarKind::Int)
                           .value.raw_bits) == 777,
                   "Packed INT_MIN % -1 mismatch")) {
            return false;
        }
    }

    // 2. FDIV (8) FLOAT_MINIMUM guard, Float CMP_EQ/LT/GTE (15/16/19) tolerance + NaN, NOT (10).
    {
        BitWriter bw;
        bw.write_opcode(13); // ASSIGN out(2), 42.0f
        bw.write_local(2, 2);
        bw.write_float(42.0f);
        bw.write_opcode(8); // FDIV out(2), a(0), b(1)
        bw.write_local(2, 2);
        bw.write_local(2, 0);
        bw.write_local(2, 1);
        bw.write_opcode(26);
        bw.write_local(2, 2);

        const std::array<std::uint64_t, 3> types{kTypeFloat, kTypeFloat, kTypeFloat};
        const auto wasm =
            TranslateRustScalar({bw.position(), 8, 2, 0, bw.data(), 2, types, kTypeFloat});
        if (!Check(wasm.has_value(), "Packed FDIV should translate")) {
            return false;
        }
        const PreparedGuest guest(*wasm);
        const std::array<PreparedGuest::ScalarValue, 2> tiny{FloatArg(1.0f), FloatArg(0.00005f)};
        const std::array<PreparedGuest::ScalarValue, 2> nan_div{
            FloatArg(1.0f), FloatArg(std::numeric_limits<float>::quiet_NaN())};
        const std::array<PreparedGuest::ScalarValue, 2> ok_div{FloatArg(1.0f), FloatArg(0.0001f)};
        const float r_tiny = std::bit_cast<float>(
            guest.invokeScalarTimed(tiny, PreparedGuest::ScalarKind::Float).value.raw_bits);
        const float r_nan = std::bit_cast<float>(
            guest.invokeScalarTimed(nan_div, PreparedGuest::ScalarKind::Float).value.raw_bits);
        const float r_ok = std::bit_cast<float>(
            guest.invokeScalarTimed(ok_div, PreparedGuest::ScalarKind::Float).value.raw_bits);
        if (!Check(std::fabs(r_tiny - 42.0f) < 1e-4f && std::fabs(r_nan - 42.0f) < 1e-4f &&
                       std::fabs(r_ok - 10000.0f) < 1.0f,
                   "Packed FDIV guard mismatch")) {
            return false;
        }
    }

    // 3. Packed NOT (10) on Float: 0.00005f and NaN are falsy -> NOT returns 1; 0.0001f -> 0.
    {
        BitWriter bw;
        bw.write_opcode(10); // NOT cond(1), x(0)
        bw.write_local(2, 1);
        bw.write_local(2, 0);
        bw.write_opcode(26);
        bw.write_local(2, 1);

        const std::array<std::uint64_t, 2> types{kTypeFloat, kTypeBool};
        const auto wasm =
            TranslateRustScalar({bw.position(), 8, 2, 0, bw.data(), 1, types, kTypeBool});
        if (!Check(wasm.has_value(), "Packed Float NOT should translate")) {
            return false;
        }
        const PreparedGuest guest(*wasm);
        const std::array<PreparedGuest::ScalarValue, 1> tiny{FloatArg(0.00005f)};
        const std::array<PreparedGuest::ScalarValue, 1> nan_arg{
            FloatArg(std::numeric_limits<float>::quiet_NaN())};
        const std::array<PreparedGuest::ScalarValue, 1> truthy{FloatArg(0.0001f)};
        if (!Check(guest.invokeScalarTimed(tiny, PreparedGuest::ScalarKind::Bool).value.raw_bits ==
                           1 &&
                       guest.invokeScalarTimed(nan_arg, PreparedGuest::ScalarKind::Bool)
                               .value.raw_bits == 1 &&
                       guest.invokeScalarTimed(truthy, PreparedGuest::ScalarKind::Bool)
                               .value.raw_bits == 0,
                   "Packed Float NOT truthiness mismatch")) {
            return false;
        }
    }

    // 4. Packed Object[] ARRAY_SETELEMENT (33) + ARRAY_RFINDELEMENT (35) with None literal.
    {
        constexpr std::uint64_t kTypeObjectArray = 11;
        BitWriter bw;
        bw.write_opcode(33); // ARRAY_SETELEMENT arr(0), 2, None
        bw.write_local(2, 0);
        bw.write_int(2);
        bw.write_none();
        bw.write_opcode(35); // ARRAY_RFINDELEMENT arr(0), out(1), None, -1
        bw.write_local(2, 0);
        bw.write_local(2, 1);
        bw.write_none();
        bw.write_int(-1);
        bw.write_opcode(26);
        bw.write_local(2, 1);

        const std::array<std::uint64_t, 2> types{kTypeObjectArray, kTypeInt};
        const auto wasm =
            TranslateRustScalar({bw.position(), 8, 2, 0, bw.data(), 1, types, kTypeInt});
        if (!Check(wasm.has_value(), "Packed Object[] None set/rfind should translate")) {
            return false;
        }

        struct ArrLog {
            bool set_ok{false};
            bool rfind_ok{false};
        } log{};

        PreparedGuest::HostCallbacks cb{};
        cb.user_data = &log;
        cb.array_set = [](void *ud, std::int32_t h, std::int32_t idx,
                          PreparedGuest::ScalarKind kind, std::uint32_t bits) -> bool {
            static_cast<ArrLog *>(ud)->set_ok =
                (h == 7 && idx == 2 && kind == PreparedGuest::ScalarKind::Object && bits == 0);
            return true;
        };
        cb.array_find = [](void *ud, std::int32_t h, PreparedGuest::ScalarKind kind,
                           std::uint32_t bits, std::int32_t start, bool rev,
                           std::int32_t *out) -> bool {
            static_cast<ArrLog *>(ud)->rfind_ok =
                (h == 7 && kind == PreparedGuest::ScalarKind::Object && bits == 0 && start == -1 &&
                 rev);
            *out = 2;
            return true;
        };
        const PreparedGuest guest(*wasm);
        const std::array<PreparedGuest::ScalarValue, 1> args{
            PreparedGuest::ScalarValue{PreparedGuest::ScalarKind::Array, 7}};
        const auto res = guest.invokeScalarTimed(args, PreparedGuest::ScalarKind::Int, &cb);
        if (!Check(log.set_ok && log.rfind_ok && res.value.raw_bits == 2,
                   "Packed Object[] None set/rfind mismatch")) {
            return false;
        }
    }

    return true;
}

bool TestPropertyFilterRouting() {
    // 1. Non-auto PROPGET on self: rejected in scalar mode, suspends in resumable mode with rk=4.
    {
        BitWriter bw;
        bw.write_opcode(28); // PROPGET "CurrentLocation", self, loc(0)
        bw.write_string("CurrentLocation");
        bw.write_member(2, 0);
        bw.write_local(2, 0);
        bw.write_opcode(26); // RETURN loc(0)
        bw.write_local(2, 0);

        const std::array<std::uint64_t, 1> types{kTypeObject};
        const PackedFunctionView view{
            bw.position(), 8, 2, 2, bw.data(), 0, types, kTypeObject, "critterspawn",
        };

        auto reject_non_auto = [](void *, const NativeCallQuery &q) -> bool {
            return !(q.is_prop_get && q.receiver_is_self && q.fn_name == "CurrentLocation");
        };
        const auto scalar = TranslateRustScalar(view, reject_non_auto, nullptr);
        if (!Check(!scalar.has_value(), "Non-auto self PROPGET must be rejected in scalar mode")) {
            return false;
        }
        const auto plan = TranslateRustResumable(view, reject_non_auto, nullptr);
        if (!Check(plan.has_value(), "Non-auto self PROPGET must translate in resumable mode")) {
            return false;
        }

        struct SuspendLog {
            bool saw_prop_get{false};
            std::string fn_name;
            std::int32_t rk{-1};
            std::int32_t dst{-1};
        } log{};

        PreparedGuest::HostCallbacks cb{};
        cb.user_data = &log;
        cb.suspend_call = [](void *ud, bool is_static, std::int32_t rk, std::uint32_t, const char *,
                             size_t, const char *fn_ptr, size_t fn_len,
                             const PreparedGuest::NativeArg *, size_t,
                             PreparedGuest::ScalarKind ret_kind, std::int32_t dst_local) -> bool {
            auto *l = static_cast<SuspendLog *>(ud);
            l->saw_prop_get = (!is_static && ret_kind == PreparedGuest::ScalarKind::Object);
            l->fn_name.assign(fn_ptr, fn_len);
            l->rk = rk;
            l->dst = dst_local;
            return true;
        };

        const PreparedGuest guest(plan->wasm);
        std::vector<std::uint8_t> mem;
        PreparedGuest::ScalarValue out_ret{};
        const int32_t st1 = guest.invokeResumableStep(
            mem, plan->state_ptr, {}, -1, nullptr, PreparedGuest::ScalarKind::Object, out_ret, &cb);
        if (!Check(st1 == 1 && log.saw_prop_get && log.rk == 4 && log.fn_name == "CurrentLocation",
                   "Resumable self PROPGET must suspend with receiver_kind=4")) {
            return false;
        }
        const PreparedGuest::ScalarValue resumed{PreparedGuest::ScalarKind::Object, 17};
        const int32_t st2 =
            guest.invokeResumableStep(mem, plan->state_ptr, {}, log.dst, &resumed,
                                      PreparedGuest::ScalarKind::Object, out_ret, &cb);
        if (!Check(st2 == 0 && out_ret.raw_bits == 17,
                   "Resumable self PROPGET resume value mismatch")) {
            return false;
        }

        // Auto PROPGET on self remains in fast scalar mode.
        auto allow_auto = [](void *, const NativeCallQuery &q) -> bool {
            return q.is_prop_get && q.receiver_is_self && q.fn_name == "CurrentLocation";
        };
        const auto scalar_auto = TranslateRustScalar(view, allow_auto, nullptr);
        if (!Check(scalar_auto.has_value(),
                   "Auto self PROPGET must stay eligible for scalar mode")) {
            return false;
        }
    }

    // 2. Non-auto PROPSET on self and local object: rejected in both scalar and resumable mode.
    {
        BitWriter self_bw;
        self_bw.write_opcode(29); // PROPSET "Modes", self, loc(0)
        self_bw.write_string("Modes");
        self_bw.write_member(2, 0);
        self_bw.write_local(2, 0);
        self_bw.write_opcode(26);
        self_bw.write_none();

        const std::array<std::uint64_t, 1> self_types{kTypeStringArray};
        const PackedFunctionView self_view{
            self_bw.position(),        8, 2, 2, self_bw.data(), 1, self_types, kTypeNone,
            "ski_activeeffectswidget",
        };
        auto reject_non_auto_set = [](void *, const NativeCallQuery &q) -> bool {
            return !(q.is_prop_set && q.fn_name == "Modes");
        };
        if (!Check(!TranslateRustScalar(self_view, reject_non_auto_set, nullptr).has_value() &&
                       !TranslateRustResumable(self_view, reject_non_auto_set, nullptr).has_value(),
                   "Non-auto self PROPSET must be rejected in scalar and resumable modes")) {
            return false;
        }
        auto allow_auto_set = [](void *, const NativeCallQuery &q) -> bool {
            return q.is_prop_set && q.receiver_is_self && q.fn_name == "Modes";
        };
        if (!Check(TranslateRustScalar(self_view, allow_auto_set, nullptr).has_value(),
                   "Auto self PROPSET must remain eligible in scalar mode")) {
            return false;
        }

        // Local object receiver passes receiver_is_local and class_name (not member_index).
        BitWriter loc_bw;
        loc_bw.write_opcode(29); // PROPSET "Modes", loc(0), loc(1)
        loc_bw.write_string("Modes");
        loc_bw.write_local(2, 0);
        loc_bw.write_local(2, 1);
        loc_bw.write_opcode(26);
        loc_bw.write_none();

        const std::array<std::uint64_t, 2> loc_types{kTypeObject, kTypeStringArray};
        const std::array<std::string_view, 2> loc_names{"SKI_WidgetBase", ""};
        const PackedFunctionView loc_view{
            loc_bw.position(), 8,         2,        0,  loc_bw.data(), 2,
            loc_types,         kTypeNone, "Caller", {}, loc_names,
        };

        struct QueryCheck {
            bool saw_local{false};
            bool allow{false};
        } qc{};

        auto check_local_set = [](void *ud, const NativeCallQuery &q) -> bool {
            auto *c = static_cast<QueryCheck *>(ud);
            c->saw_local = (q.is_prop_set && q.receiver_is_local && !q.receiver_is_self &&
                            q.class_name == "SKI_WidgetBase" && q.fn_name == "Modes");
            return c->allow;
        };
        if (!Check(!TranslateRustResumable(loc_view, check_local_set, &qc).has_value() &&
                       qc.saw_local,
                   "Non-auto local PROPSET must pass receiver_is_local and reject")) {
            return false;
        }
        qc.allow = true;
        if (!Check(TranslateRustResumable(loc_view, check_local_set, &qc).has_value(),
                   "Auto local PROPSET must remain eligible in resumable mode")) {
            return false;
        }
    }

    // 3. Non-sync CALLPARENT suspends for OSR (with first_step_suspends=true at ip=0);
    // sync CALLPARENT stays non-suspending.
    {
        BitWriter bw;
        const std::uint32_t ip0_bit = bw.position();
        bw.write_opcode(24); // CALLPARENT "OnConfigManagerReady", none
        bw.write_bits(9, 0);
        bw.write_string("OnConfigManagerReady");
        bw.write_none();
        const std::uint32_t ip1_bit = bw.position();
        bw.write_opcode(26);
        bw.write_none();

        const std::array<std::uint64_t, 0> types{};
        const PackedFunctionView view{
            bw.position(), 8, 1, 0, bw.data(), 0, types, kTypeNone, "MCM_ConfigBase",
        };
        auto reject_all = [](void *, const NativeCallQuery &) -> bool { return false; };
        auto allow_parent = [](void *, const NativeCallQuery &q) -> bool {
            return q.is_parent && q.fn_name == "OnConfigManagerReady";
        };
        const auto suspend_plan = TranslateRustResumable(view, reject_all, nullptr);
        if (!Check(suspend_plan.has_value() && suspend_plan->first_step_suspends &&
                       suspend_plan->step_bit_offsets.size() == 2 &&
                       suspend_plan->step_bit_offsets[0] == ip0_bit &&
                       suspend_plan->step_bit_offsets[1] == ip1_bit,
                   "Non-sync CALLPARENT at ip=0 must record first_step_suspends and bit offsets")) {
            return false;
        }
        const auto sync_plan = TranslateRustResumable(view, allow_parent, nullptr);
        if (!Check(sync_plan.has_value() && !sync_plan->first_step_suspends,
                   "Sync CALLPARENT must remain non-suspending in resumable mode")) {
            return false;
        }
    }

    // 4. Typed non-Form object ARRAY_CREATE rejected; Form[] stays eligible.
    {
        BitWriter bw;
        bw.write_opcode(30); // ARRAY_CREATE loc(0), 128
        bw.write_local(2, 0);
        bw.write_int(128);
        bw.write_opcode(26);
        bw.write_none();

        const std::array<std::uint64_t, 1> typed_obj_arr{0x1001ULL};
        const std::array<std::string_view, 1> cfg_names{"SKI_ConfigBase"};
        const std::array<std::string_view, 1> form_names{"Form"};
        const PackedFunctionView cfg_view{
            bw.position(),       8,  2,         0, bw.data(), 0, typed_obj_arr, kTypeNone,
            "SKI_ConfigManager", {}, cfg_names,
        };
        const PackedFunctionView form_view{
            bw.position(), 8,  2,          0, bw.data(), 0, typed_obj_arr, kTypeNone,
            "FormHolder",  {}, form_names,
        };
        if (!Check(!TranslateRustScalar(cfg_view).has_value() &&
                       !TranslateRustResumable(cfg_view).has_value(),
                   "Typed non-Form object ARRAY_CREATE must be rejected")) {
            return false;
        }
        if (!Check(TranslateRustScalar(form_view).has_value(),
                   "Form[] ARRAY_CREATE must remain eligible")) {
            return false;
        }
    }

    return true;
}

bool TestOsrDeoptimizationMetadataAndSnapshot() {
    // Function with early-return fast path and suspending OSR path that mutates
    // Int, Float, Bool, String, Object, and Array locals before CALLSTATIC Utility.Wait.
    // Slots:
    //   0: param flag (Bool)
    //   1: param obj  (Object)
    //   2: param arr  (Int[])
    //   3: local i    (Int)
    //   4: local f    (Float)
    //   5: local s    (String)
    BitWriter bw;
    std::vector<std::uint32_t> expected_offsets;

    // ip 0: ASSIGN i(3), 42
    expected_offsets.push_back(bw.position());
    bw.write_opcode(13);
    bw.write_local(3, 3);
    bw.write_int(42);

    // ip 1: ASSIGN f(4), 3.5f
    expected_offsets.push_back(bw.position());
    bw.write_opcode(13);
    bw.write_local(3, 4);
    bw.write_float(3.5f);

    // ip 2: STRCAT s(5), "osr-", "ok"
    expected_offsets.push_back(bw.position());
    bw.write_opcode(27);
    bw.write_local(3, 5);
    bw.write_string("osr-");
    bw.write_string("ok");

    // ip 3: JMPF flag(0) -> ip 7 (early return when flag == false)
    expected_offsets.push_back(bw.position());
    bw.write_opcode(22);
    bw.write_local(3, 0);
    const std::uint32_t jmpf_target_pos = bw.position();
    bw.write_bits(10, 0); // patched below

    // ip 4: IADD i(3), i(3), 8  => i = 50
    expected_offsets.push_back(bw.position());
    bw.write_opcode(1);
    bw.write_local(3, 3);
    bw.write_local(3, 3);
    bw.write_int(8);

    // ip 5: CALLSTATIC Utility.Wait(0.1f) -> none (suspending OSR point!)
    expected_offsets.push_back(bw.position());
    const std::uint32_t suspend_ip = 5;
    bw.write_opcode(25);
    bw.write_bits(9, 1); // 1 arg
    bw.write_string("Utility");
    bw.write_string("Wait");
    bw.write_none();
    bw.write_float(0.1f);

    // ip 6: RETURN i(3)
    expected_offsets.push_back(bw.position());
    bw.write_opcode(26);
    bw.write_local(3, 3);

    // ip 7: RETURN 99 (fast early-return path)
    const std::uint32_t fast_ret_bit = bw.position();
    expected_offsets.push_back(fast_ret_bit);
    bw.write_opcode(26);
    bw.write_int(99);

    // Patch JMPF target bit offset (10 bits at jmpf_target_pos).
    bw.patch_bits(jmpf_target_pos, 10, fast_ret_bit);

    const std::array<std::uint64_t, 6> types{
        kTypeBool, kTypeObject, kTypeIntArray, kTypeInt, kTypeFloat, kTypeString,
    };
    const PackedFunctionView view{
        bw.position(), 10, 3, 0, bw.data(), 3, types, kTypeInt, "OsrTest",
    };

    auto reject_all = [](void *, const NativeCallQuery &) -> bool { return false; };
    const auto plan = TranslateRustResumable(view, reject_all, nullptr);
    if (!Check(plan.has_value(), "OSR test function must translate")) {
        return false;
    }
    if (!Check(!plan->first_step_suspends, "OSR test function must not mark first_step_suspends")) {
        return false;
    }
    if (!Check(plan->step_bit_offsets == expected_offsets,
               "OSR step_bit_offsets must match packed bytecode positions 1-to-1")) {
        return false;
    }

    const PreparedGuest guest(plan->wasm);
    bool saw_suspend = false;
    PreparedGuest::HostCallbacks cb{};
    cb.user_data = &saw_suspend;
    cb.suspend_call = [](void *ud, bool, std::int32_t, std::uint32_t, const char *, size_t,
                         const char *, size_t, const PreparedGuest::NativeArg *, size_t,
                         PreparedGuest::ScalarKind, std::int32_t) -> bool {
        *static_cast<bool *>(ud) = true;
        return true;
    };

    // 1. Fast path (flag == false): completes synchronously with status=0, return=99, no suspend.
    {
        saw_suspend = false;
        std::vector<std::uint8_t> mem;
        PreparedGuest::ScalarValue out_ret{};
        const std::array<PreparedGuest::ScalarValue, 3> args{
            PreparedGuest::ScalarValue{PreparedGuest::ScalarKind::Bool, 0},
            PreparedGuest::ScalarValue{PreparedGuest::ScalarKind::Object, 11},
            PreparedGuest::ScalarValue{PreparedGuest::ScalarKind::Array, 22},
        };
        const int32_t st = guest.invokeResumableStep(mem, plan->state_ptr, args, -1, nullptr,
                                                     PreparedGuest::ScalarKind::Int, out_ret, &cb);
        if (!Check(st == 0 && !saw_suspend && out_ret.raw_bits == 99,
                   "OSR early-return fast path must finish synchronously without suspending")) {
            return false;
        }
    }

    // 2. OSR path (flag == true): suspends at ip=5 with exact next_ip and materialized slot values.
    {
        saw_suspend = false;
        std::vector<std::uint8_t> mem;
        PreparedGuest::ScalarValue out_ret{};
        const std::array<PreparedGuest::ScalarValue, 3> args{
            PreparedGuest::ScalarValue{PreparedGuest::ScalarKind::Bool, 1},
            PreparedGuest::ScalarValue{PreparedGuest::ScalarKind::Object, 11},
            PreparedGuest::ScalarValue{PreparedGuest::ScalarKind::Array, 22},
        };
        const int32_t st = guest.invokeResumableStep(mem, plan->state_ptr, args, -1, nullptr,
                                                     PreparedGuest::ScalarKind::Int, out_ret, &cb);
        if (!Check(st == 1 && saw_suspend, "OSR path must suspend cleanly at Utility.Wait")) {
            return false;
        }
        const auto read_u32 = [&](std::size_t off) -> std::uint32_t {
            std::uint32_t v = 0;
            std::memcpy(&v, mem.data() + off, sizeof(v));
            return v;
        };
        const std::uint32_t next_ip = read_u32(plan->state_ptr);
        if (!Check(next_ip == suspend_ip + 1 &&
                       plan->step_bit_offsets[next_ip - 1] == expected_offsets[suspend_ip],
                   "OSR next_ip must map to the exact suspending call bit offset")) {
            return false;
        }
        const std::uint32_t slot0_bool = read_u32(plan->state_ptr + 12 + 0 * 4);
        const std::uint32_t slot1_obj = read_u32(plan->state_ptr + 12 + 1 * 4);
        const std::uint32_t slot2_arr = read_u32(plan->state_ptr + 12 + 2 * 4);
        const std::uint32_t slot3_int = read_u32(plan->state_ptr + 12 + 3 * 4);
        const std::uint32_t slot4_flt_bits = read_u32(plan->state_ptr + 12 + 4 * 4);
        const std::uint32_t slot5_str = read_u32(plan->state_ptr + 12 + 5 * 4);
        float slot4_flt = 0.0f;
        std::memcpy(&slot4_flt, &slot4_flt_bits, sizeof(slot4_flt));
        const std::size_t str_off = slot5_str >> 16;
        const std::size_t str_len = slot5_str & 0xFFFFU;
        const std::string slot5_text(str_off + str_len <= mem.size()
                                         ? reinterpret_cast<const char *>(mem.data() + str_off)
                                         : "",
                                     str_off + str_len <= mem.size() ? str_len : 0);
        if (!Check(slot0_bool == 1 && slot1_obj == 11 && slot2_arr == 22 && slot3_int == 50 &&
                       slot4_flt == 3.5f && slot5_text == "osr-ok",
                   "OSR memory snapshot must preserve all mutated local slot values")) {
            return false;
        }
    }

    return true;
}

} // namespace

int main() {
    try {
        if (!TestAffineAndLargeInt() || !TestSumLoop() || !TestIntDivModAndWraparoundCmp() ||
            !TestFloatAndCast() || !TestVoidReturnAndNoneLocal() || !TestStringsAndArrays() ||
            !TestHostCallbacks() || !TestMixedCallEligibility() || !TestResumableLoop() ||
            !TestConstReturnAndRejections() || !TestPhase1OpcodeParity() ||
            !TestLargePackedFunctions() || !TestFullPackedOpcodeCoverage() ||
            !TestPropertyFilterRouting() || !TestOsrDeoptimizationMetadataAndSnapshot()) {
            return 1;
        }
        std::puts("Translator checks passed.");
        return 0;
    } catch (const std::exception &err) {
        std::fprintf(stderr, "UNHANDLED EXCEPTION: %s\n", err.what());
        return 1;
    }
}
