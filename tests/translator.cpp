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

#include <wasmtime.h>

namespace {

using skyrim_wasm::runtime::PackedFunctionView;
using skyrim_wasm::runtime::PreparedGuest;
using skyrim_wasm::runtime::TranslatePackedFunction;

constexpr std::uint64_t kTypeString = 2;
constexpr std::uint64_t kTypeInt = 3;
constexpr std::uint64_t kTypeFloat = 4;
constexpr std::uint64_t kTypeBool = 5;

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
        // Packed BSFixedString pointers omit two low bits. Literal addresses
        // need not be aligned, so own a stable, word-aligned copy per operand.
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
    std::vector<std::unique_ptr<std::uint32_t[]>> strings_;
    std::vector<std::uint64_t> words_;
    std::uint32_t bit_pos_{0};
};

wasmtime_val_t InvokeWasm(std::span<const std::uint8_t> module_bytes,
                          std::span<const wasmtime_val_t> args) {
    std::unique_ptr<wasm_engine_t, decltype(&wasm_engine_delete)> engine{wasm_engine_new(),
                                                                         wasm_engine_delete};
    wasmtime_module_t *raw_module = nullptr;
    if (auto *err = wasmtime_module_new(engine.get(), module_bytes.data(), module_bytes.size(),
                                        &raw_module)) {
        wasm_name_t msg;
        wasmtime_error_message(err, &msg);
        std::string detail(msg.data, msg.size);
        wasm_name_delete(&msg);
        wasmtime_error_delete(err);
        throw std::runtime_error("wasmtime_module_new failed: " + detail);
    }
    std::unique_ptr<wasmtime_module_t, decltype(&wasmtime_module_delete)> module{
        raw_module, wasmtime_module_delete};

    std::unique_ptr<wasmtime_store_t, decltype(&wasmtime_store_delete)> store{
        wasmtime_store_new(engine.get(), nullptr, nullptr), wasmtime_store_delete};
    auto *ctx = wasmtime_store_context(store.get());

    wasmtime_instance_t instance{};
    wasm_trap_t *trap = nullptr;
    if (auto *err = wasmtime_instance_new(ctx, module.get(), nullptr, 0, &instance, &trap)) {
        wasmtime_error_delete(err);
        throw std::runtime_error("wasmtime_instance_new failed");
    }
    if (trap != nullptr) {
        wasm_trap_delete(trap);
        throw std::runtime_error("wasmtime_instance_new trapped");
    }

    wasmtime_extern_t entry{};
    if (!wasmtime_instance_export_get(ctx, &instance, "run", 3, &entry) ||
        entry.kind != WASMTIME_EXTERN_FUNC) {
        throw std::runtime_error("missing run export");
    }
    const wasmtime_func_t func = entry.of.func;
    wasmtime_extern_delete(&entry);

    wasmtime_val_t result{};
    if (auto *err = wasmtime_func_call(ctx, &func, args.data(), args.size(), &result, 1, &trap)) {
        wasmtime_error_delete(err);
        throw std::runtime_error("wasmtime_func_call failed");
    }
    if (trap != nullptr) {
        wasm_trap_delete(trap);
        throw std::runtime_error("wasmtime_func_call trapped");
    }
    return result;
}

wasmtime_val_t I32Val(std::int32_t v) {
    wasmtime_val_t val{};
    val.kind = WASMTIME_I32;
    val.of.i32 = v;
    return val;
}

wasmtime_val_t F32Val(float v) {
    wasmtime_val_t val{};
    val.kind = WASMTIME_F32;
    val.of.f32 = v;
    return val;
}

bool Check(bool cond, const char *msg) {
    if (!cond) {
        std::fprintf(stderr, "FAILED: %s\n", msg);
    }
    return cond;
}

bool TestAffine() {
    BitWriter bw;
    // local 0 = n, local 1 = tmp, local 2 = res (Probe.Affine: n * 3 - 7)
    bw.write_opcode(5); // IMUL tmp, n, 3
    bw.write_local(2, 1);
    bw.write_local(2, 0);
    bw.write_int(3);

    bw.write_opcode(1); // IADD res, tmp, -7
    bw.write_local(2, 2);
    bw.write_local(2, 1);
    bw.write_int(-7);

    bw.write_opcode(26); // RETURN res
    bw.write_local(2, 2);

    const std::array<std::uint64_t, 3> types{kTypeInt, kTypeInt, kTypeInt};
    PackedFunctionView view{bw.position(), 8, 2, 0, bw.data(), 1, types};
    const auto wasm = TranslatePackedFunction(view);
    if (!Check(wasm.has_value(), "Affine should translate")) {
        return false;
    }

    PreparedGuest guest(*wasm);
    return Check(guest.invoke(16) == 41 && guest.invoke(0) == -7 && guest.invoke(-5) == -22,
                 "Affine outputs mismatch");
}

bool TestSumLoop() {
    // local 0 = n, local 1 = acc, local 2 = i, local 3 = cond
    BitWriter bw;
    bw.write_opcode(13); // ASSIGN acc, 0
    bw.write_local(2, 1);
    bw.write_int(0);

    bw.write_opcode(13); // ASSIGN i, 0
    bw.write_local(2, 2);
    bw.write_int(0);

    const std::uint32_t loop_start = bw.position();
    bw.write_opcode(16); // CMP_LT cond, i, n
    bw.write_local(2, 3);
    bw.write_local(2, 2);
    bw.write_local(2, 0);

    bw.write_opcode(22); // JMPF cond, exit
    bw.write_local(2, 3);
    const std::uint32_t jmpf_patch = bw.position();
    bw.write_bits(10, 0);

    bw.write_opcode(1); // IADD acc, acc, i
    bw.write_local(2, 1);
    bw.write_local(2, 1);
    bw.write_local(2, 2);

    bw.write_opcode(1); // IADD i, i, 1
    bw.write_local(2, 2);
    bw.write_local(2, 2);
    bw.write_int(1);

    bw.write_opcode(20); // JMP loop_start
    bw.write_bits(10, loop_start);

    bw.patch_bits(jmpf_patch, 10, bw.position());

    bw.write_opcode(26); // RETURN acc
    bw.write_local(2, 1);

    const std::array<std::uint64_t, 4> types{kTypeInt, kTypeInt, kTypeInt, kTypeBool};
    PackedFunctionView view{bw.position(), 10, 2, 0, bw.data(), 1, types};
    const auto wasm = TranslatePackedFunction(view);
    if (!Check(wasm.has_value(), "Sum should translate")) {
        return false;
    }

    PreparedGuest guest(*wasm);
#ifdef SKYRIM_RUST_COMPILER
    const auto rust = skyrim_wasm::runtime::TranslateRustScalar(view);
    if (!Check(rust.has_value(), "Rust Sum should translate")) {
        return false;
    }

    PreparedGuest compiled(*rust);
    for (int n : {-1, 0, 1, 10, 100}) {
        if (!Check(compiled.invoke(n) == guest.invoke(n), "Rust Sum differs from C++")) {
            return false;
        }
    }
#endif

    return Check(guest.invoke(0) == 0 && guest.invoke(10) == 45 && guest.invoke(100) == 4950,
                 "Sum outputs mismatch");
}

bool TestNegateAndLargeInt() {
    BitWriter bw;
    bw.write_opcode(11); // INEG local1, local0
    bw.write_local(1, 1);
    bw.write_local(1, 0);

    bw.write_opcode(26); // RETURN local1
    bw.write_local(1, 1);

    const std::array<std::uint64_t, 2> types{kTypeInt, kTypeInt};
    PackedFunctionView view{bw.position(), 8, 1, 0, bw.data(), 1, types};
    const auto wasm = TranslatePackedFunction(view);
    if (!Check(wasm.has_value(), "Negate should translate")) {
        return false;
    }

    PreparedGuest guest(*wasm);
    const std::int32_t min_i32 = std::numeric_limits<std::int32_t>::min();
    return Check(guest.invoke(7) == -7 && guest.invoke(min_i32) == min_i32,
                 "Negate outputs mismatch");
}

bool TestIntDivAndMod() {
    // (a, b) -> (a / b) * 100 + (a % b); local 2 = q, local 3 = r, local 4 = res
    BitWriter bw;
    bw.write_opcode(13); // ASSIGN q, 777 (sentinel to verify div-by-zero skips store)
    bw.write_local(3, 2);
    bw.write_int(777);

    bw.write_opcode(13); // ASSIGN r, 888
    bw.write_local(3, 3);
    bw.write_int(888);

    bw.write_opcode(7); // IDIV q, a, b
    bw.write_local(3, 2);
    bw.write_local(3, 0);
    bw.write_local(3, 1);

    bw.write_opcode(9); // IMOD r, a, b
    bw.write_local(3, 3);
    bw.write_local(3, 0);
    bw.write_local(3, 1);

    bw.write_opcode(5); // IMUL res, q, 100
    bw.write_local(3, 4);
    bw.write_local(3, 2);
    bw.write_int(100);

    bw.write_opcode(1); // IADD res, res, r
    bw.write_local(3, 4);
    bw.write_local(3, 4);
    bw.write_local(3, 3);

    bw.write_opcode(26); // RETURN res
    bw.write_local(3, 4);

    const std::array<std::uint64_t, 5> types{kTypeInt, kTypeInt, kTypeInt, kTypeInt, kTypeInt};
    const auto wasm =
        TranslatePackedFunction({bw.position(), 8, 3, 0, bw.data(), 2, types, kTypeInt});
    if (!Check(wasm.has_value(), "IDIV/IMOD should translate")) {
        return false;
    }

    auto call = [&](std::int32_t a, std::int32_t b) {
        const std::array<wasmtime_val_t, 2> args{I32Val(a), I32Val(b)};
        return InvokeWasm(*wasm, args).of.i32;
    };

    if (!Check(call(23, 5) == 403 && call(-23, 5) == -403 && call(23, -5) == -397,
               "IDIV/IMOD normal cases mismatch")) {
        return false;
    }
    // Divide by zero leaves q=777, r=888 -> 777*100 + 888 = 78588
    if (!Check(call(10, 0) == 78588, "IDIV/IMOD div-by-zero guard mismatch")) {
        return false;
    }

    // Separate test for INT32_MIN / -1 and INT32_MIN % -1 without overflow.
    BitWriter min_bw;
    min_bw.write_opcode(7); // IDIV local2, local0, local1
    min_bw.write_local(2, 2);
    min_bw.write_local(2, 0);
    min_bw.write_local(2, 1);
    min_bw.write_opcode(9); // IMOD local3, local0, local1
    min_bw.write_local(2, 3);
    min_bw.write_local(2, 0);
    min_bw.write_local(2, 1);
    min_bw.write_opcode(1); // IADD local2, local2, local3
    min_bw.write_local(2, 2);
    min_bw.write_local(2, 2);
    min_bw.write_local(2, 3);
    min_bw.write_opcode(26);
    min_bw.write_local(2, 2);

    const std::array<std::uint64_t, 4> min_types{kTypeInt, kTypeInt, kTypeInt, kTypeInt};
    const auto min_wasm = TranslatePackedFunction(
        {min_bw.position(), 8, 2, 0, min_bw.data(), 2, min_types, kTypeInt});
    if (!Check(min_wasm.has_value(), "INT32_MIN IDIV/IMOD should translate")) {
        return false;
    }
    const std::int32_t min_i32 = std::numeric_limits<std::int32_t>::min();
    const std::array<wasmtime_val_t, 2> min_args{I32Val(min_i32), I32Val(-1)};
    return Check(InvokeWasm(*min_wasm, min_args).of.i32 == min_i32,
                 "INT32_MIN / -1 guard mismatch");
}

bool TestFloatArithmeticAndMultiArg() {
    // Float(Float a, Float b, Int scale):
    // res = -((a + b) - 1.5f) * 2.0f / b (when scale != 0, else 99.0f)
    // local 0=a, 1=b, 2=scale, 3=t1, 4=t2
    BitWriter bw;
    bw.write_opcode(2); // FADD t1, a, b
    bw.write_local(3, 3);
    bw.write_local(3, 0);
    bw.write_local(3, 1);

    bw.write_opcode(4); // FSUB t1, t1, 1.5f
    bw.write_local(3, 3);
    bw.write_local(3, 3);
    bw.write_float(1.5f);

    bw.write_opcode(6); // FMUL t1, t1, 2.0f
    bw.write_local(3, 3);
    bw.write_local(3, 3);
    bw.write_float(2.0f);

    bw.write_opcode(12); // FNEG t1, t1
    bw.write_local(3, 3);
    bw.write_local(3, 3);

    bw.write_opcode(13); // ASSIGN t2, 99.0f (sentinel if FDIV skips store)
    bw.write_local(3, 4);
    bw.write_float(99.0f);

    bw.write_opcode(8); // FDIV t2, t1, b
    bw.write_local(3, 4);
    bw.write_local(3, 3);
    bw.write_local(3, 1);

    bw.write_opcode(26); // RETURN t2
    bw.write_local(3, 4);

    const std::array<std::uint64_t, 5> types{kTypeFloat, kTypeFloat, kTypeInt, kTypeFloat,
                                             kTypeFloat};
    const PackedFunctionView view{bw.position(), 8, 3, 0, bw.data(), 3, types, kTypeFloat};
    const auto wasm = TranslatePackedFunction(view);
    if (!Check(wasm.has_value(), "Float multi-arg should translate")) {
        return false;
    }

#ifdef SKYRIM_RUST_COMPILER
    const auto rust = skyrim_wasm::runtime::TranslateRustScalar(view);
    if (!Check(rust.has_value(), "Rust Float signature rejected")) {
        return false;
    }

    for (float divisor :
         {2.0f, 0.0001f, -0.0001f, 0.00001f, -0.0f, std::numeric_limits<float>::quiet_NaN()}) {
        const std::array<wasmtime_val_t, 3> args{F32Val(3.5f), F32Val(divisor), I32Val(1)};
        if (!Check(InvokeWasm(*rust, args).of.f32 == InvokeWasm(*wasm, args).of.f32,
                   "Rust Float arithmetic or division guard differs from C++")) {
            return false;
        }
    }
#endif

    auto call = [&](float a, float b, std::int32_t s) {
        const std::array<wasmtime_val_t, 3> args{F32Val(a), F32Val(b), I32Val(s)};
        return InvokeWasm(*wasm, args).of.f32;
    };

    // a=3.5, b=2.0 -> -((3.5+2.0)-1.5)*2.0 / 2.0 = -4.0
    if (!Check(std::fabs(call(3.5f, 2.0f, 1) - (-4.0f)) < 1e-6f, "Float arithmetic mismatch")) {
        return false;
    }
    // b=0.00001f (< FLOAT_MINIMUM 0.0001f) -> FDIV skips store, returns 99.0f
    if (!Check(call(3.5f, 0.00001f, 1) == 99.0f, "FDIV FLOAT_MINIMUM guard mismatch")) {
        return false;
    }
    return true;
}

bool TestNotAndCmpEq() {
    // Bool(Int a, Int b, Float f1, Float f2, Bool flag):
    // Tests NOT on Int/Bool/Float and CMP_EQ on Int/Bool/Float (with FLOAT_MINIMUM).
    // local 0=a, 1=b, 2=f1, 3=f2, 4=flag, 5=c1, 6=res
    BitWriter clean;
    clean.write_opcode(15); // CMP_EQ c1, a, b
    clean.write_local(3, 5);
    clean.write_local(3, 0);
    clean.write_local(3, 1);

    clean.write_opcode(22); // JMPF c1, ret_not_f1
    clean.write_local(3, 5);
    const std::uint32_t p1 = clean.position();
    clean.write_bits(10, 0);

    clean.write_opcode(15); // CMP_EQ c1, f1, f2
    clean.write_local(3, 5);
    clean.write_local(3, 2);
    clean.write_local(3, 3);

    clean.write_opcode(22); // JMPF c1, inner_else
    clean.write_local(3, 5);
    const std::uint32_t p2 = clean.position();
    clean.write_bits(10, 0);

    clean.write_opcode(15); // CMP_EQ res, flag, true
    clean.write_local(3, 6);
    clean.write_local(3, 4);
    clean.write_bool(true);

    clean.write_opcode(20); // JMP inner_end
    const std::uint32_t p2_end = clean.position();
    clean.write_bits(10, 0);

    clean.patch_bits(p2, 10, clean.position());
    clean.write_opcode(10); // NOT res, f1
    clean.write_local(3, 6);
    clean.write_local(3, 2);

    clean.patch_bits(p2_end, 10, clean.position());
    clean.write_opcode(20); // JMP outer_end
    const std::uint32_t p1_end = clean.position();
    clean.write_bits(10, 0);

    clean.patch_bits(p1, 10, clean.position());
    clean.write_opcode(10); // NOT res, a
    clean.write_local(3, 6);
    clean.write_local(3, 0);

    clean.patch_bits(p1_end, 10, clean.position());
    clean.write_opcode(26); // RETURN res
    clean.write_local(3, 6);

    const std::array<std::uint64_t, 7> types{kTypeInt,  kTypeInt,  kTypeFloat, kTypeFloat,
                                             kTypeBool, kTypeBool, kTypeBool};
    const PackedFunctionView view{clean.position(), 10, 3, 0, clean.data(), 5, types, kTypeBool};
    const auto wasm = TranslatePackedFunction(view);
    if (!Check(wasm.has_value(), "NOT and CMP_EQ should translate")) {
        return false;
    }

#ifdef SKYRIM_RUST_COMPILER
    const auto rust = skyrim_wasm::runtime::TranslateRustScalar(view);
    if (!Check(rust.has_value(), "Rust mixed Bool signature rejected")) {
        return false;
    }

    for (float value :
         {0.0f, -0.0f, 0.00005f, 0.0001f, 0.001f, 1.0f, std::numeric_limits<float>::quiet_NaN()}) {
        const std::array<wasmtime_val_t, 5> args{I32Val(5), I32Val(5), F32Val(value), F32Val(0),
                                                 I32Val(1)};
        if (!Check(InvokeWasm(*rust, args).of.i32 == InvokeWasm(*wasm, args).of.i32,
                   "Rust mixed Bool result differs from C++")) {
            return false;
        }
    }
#endif

    auto call = [&](std::int32_t a, std::int32_t b, float f1, float f2, bool flag) {
        const std::array<wasmtime_val_t, 5> args{I32Val(a), I32Val(b), F32Val(f1), F32Val(f2),
                                                 I32Val(flag ? 1 : 0)};
        return InvokeWasm(*wasm, args).of.i32;
    };

    // a==b, |f1-f2|<=0.0001f -> returns flag==true
    if (!Check(call(5, 5, 1.0f, 1.00005f, true) == 1 && call(5, 5, 1.0f, 1.00005f, false) == 0,
               "CMP_EQ Bool/Float tolerance mismatch")) {
        return false;
    }
    // a==b, |f1-f2|>0.0001f -> returns !f1
    if (!Check(call(5, 5, 0.0f, 1.0f, false) == 1 && call(5, 5, -0.0f, 1.0f, false) == 1 &&
                   call(5, 5, 2.0f, 1.0f, false) == 0,
               "NOT Float mismatch")) {
        return false;
    }
    // a!=b -> returns !a
    return Check(call(0, 1, 0.0f, 0.0f, false) == 1 && call(3, 1, 0.0f, 0.0f, false) == 0,
                 "NOT Int mismatch");
}

bool TestForwardBranchesIfElseAndLoop() {
    // Count even numbers in [0, n) using while loop + nested if (JMPT) / else (JMP).
    // local 0 = n, local 1 = acc, local 2 = i, local 3 = rem, local 4 = cond
    BitWriter bw;
    bw.write_opcode(13); // ASSIGN acc, 0
    bw.write_local(3, 1);
    bw.write_int(0);

    bw.write_opcode(13); // ASSIGN i, 0
    bw.write_local(3, 2);
    bw.write_int(0);

    const std::uint32_t loop_start = bw.position();
    bw.write_opcode(16); // CMP_LT cond, i, n
    bw.write_local(3, 4);
    bw.write_local(3, 2);
    bw.write_local(3, 0);

    bw.write_opcode(22); // JMPF cond, loop_exit
    bw.write_local(3, 4);
    const std::uint32_t loop_exit_patch = bw.position();
    bw.write_bits(10, 0);

    bw.write_opcode(9); // IMOD rem, i, 2
    bw.write_local(3, 3);
    bw.write_local(3, 2);
    bw.write_int(2);

    bw.write_opcode(21); // JMPT rem, else_odd (if rem == 0, even!)
    bw.write_local(3, 3);
    const std::uint32_t jmpt_patch = bw.position();
    bw.write_bits(10, 0);

    bw.write_opcode(1); // IADD acc, acc, i (even branch)
    bw.write_local(3, 1);
    bw.write_local(3, 1);
    bw.write_local(3, 2);

    bw.write_opcode(20); // JMP after_if
    const std::uint32_t else_jmp_patch = bw.position();
    bw.write_bits(10, 0);

    bw.patch_bits(jmpt_patch, 10, bw.position());
    bw.write_opcode(1); // IADD acc, acc, 1 (odd branch)
    bw.write_local(3, 1);
    bw.write_local(3, 1);
    bw.write_int(1);

    bw.patch_bits(else_jmp_patch, 10, bw.position());
    bw.write_opcode(1); // IADD i, i, 1
    bw.write_local(3, 2);
    bw.write_local(3, 2);
    bw.write_int(1);

    bw.write_opcode(20); // JMP loop_start
    bw.write_bits(10, loop_start);

    bw.patch_bits(loop_exit_patch, 10, bw.position());
    bw.write_opcode(26); // RETURN acc
    bw.write_local(3, 1);

    const std::array<std::uint64_t, 5> types{kTypeInt, kTypeInt, kTypeInt, kTypeInt, kTypeBool};
    const auto wasm = TranslatePackedFunction({bw.position(), 10, 3, 0, bw.data(), 1, types});
    if (!Check(wasm.has_value(), "Loop with nested JMPT/else should translate")) {
        return false;
    }

    PreparedGuest guest(*wasm);
    // n=6: i=0(+0), 1(+1), 2(+2), 3(+1), 4(+4), 5(+1) => 9
    return Check(guest.invoke(0) == 0 && guest.invoke(6) == 9,
                 "Loop with nested JMPT/else outputs mismatch");
}

bool TestRejections() {
    BitWriter bw;
    bw.write_opcode(14); // CAST local0(Int), "hello"(String) -> non-scalar must be rejected
    bw.write_local(1, 0);
    bw.write_string("hello");
    bw.write_opcode(26);
    bw.write_local(1, 0);

    const std::array<std::uint64_t, 1> types{kTypeInt};
    if (!Check(!TranslatePackedFunction({bw.position(), 8, 1, 0, bw.data(), 1, types}).has_value(),
               "Non-scalar CAST should be rejected")) {
        return false;
    }

    BitWriter valid_ret;
    valid_ret.write_opcode(26);
    valid_ret.write_local(1, 0);
    const std::array<std::uint64_t, 2> bad_types{kTypeInt, 9ULL};
    if (!Check(!TranslatePackedFunction(
                    {valid_ret.position(), 8, 1, 0, valid_ret.data(), 2, bad_types})
                    .has_value(),
               "Unsupported parameter raw type should be rejected")) {
        return false;
    }

    BitWriter member_read;
    member_read.write_opcode(13); // ASSIGN local0, member(1)
    member_read.write_local(1, 0);
    member_read.write_bits(3, 7);
    member_read.write_bits(3, 1);
    member_read.write_opcode(26);
    member_read.write_local(1, 0);
    std::string member_reason;
    if (!Check(!TranslatePackedFunction(
                    {member_read.position(), 8, 1, 3, member_read.data(), 1, types}, &member_reason)
                       .has_value() &&
                   member_reason.starts_with("invalid instruction operands"),
               ("Member variable operand should decode and reject cleanly: " + member_reason)
                   .c_str())) {
        return false;
    }

#ifdef SKYRIM_RUST_COMPILER
    for (const auto &invalid :
         {PackedFunctionView{bw.position(), 8, 1, 0, bw.data(), 1, types},
          PackedFunctionView{valid_ret.position(), 8, 1, 0, valid_ret.data(), 2, bad_types},
          PackedFunctionView{member_read.position(), 8, 1, 3, member_read.data(), 1, types}}) {
        if (!Check(!skyrim_wasm::runtime::TranslateRustScalar(invalid) &&
                       !skyrim_wasm::runtime::TranslateRustResumable(invalid),
                   "Rust must reject an invalid cast, raw type or reserved member")) {
            return false;
        }
    }
#endif

    alignas(8) static constexpr char kPropName[] = "MyProp";
    alignas(8) static constexpr char kMethodName[] = "GetValue";
    BitWriter call_prop;
    call_prop.write_opcode(28); // PROPGET "MyProp", local0, local0
    call_prop.write_string(kPropName);
    call_prop.write_local(1, 0);
    call_prop.write_local(1, 0);
    call_prop.write_opcode(23); // CALLMETHOD local0.GetValue() -> local0 (0 args)
    call_prop.write_bits(9, 0);
    call_prop.write_local(1, 0);
    call_prop.write_string(kMethodName);
    call_prop.write_local(1, 0);
    call_prop.write_opcode(26);
    call_prop.write_local(1, 0);
    std::string cp_reason;
    if (!Check(!TranslatePackedFunction({call_prop.position(), 8, 1, 0, call_prop.data(), 1, types},
                                        &cp_reason)
                       .has_value() &&
                   cp_reason.starts_with("unsupported opcode 28 at bit 0"),
               "PROPGET and CALLMETHOD should decode cleanly and reject at emit")) {
        return false;
    }

    if (!Check(!TranslatePackedFunction({valid_ret.position(), 8, 1, 0, valid_ret.data(), 2, types})
                    .has_value(),
               "param_count > var_raw_types.size() should be rejected")) {
        return false;
    }

    BitWriter bool_ret;
    bool_ret.write_opcode(16); // CMP_LT local1 (Bool), local0, 1
    bool_ret.write_local(1, 1);
    bool_ret.write_local(1, 0);
    bool_ret.write_int(1);
    bool_ret.write_opcode(26); // RETURN local1 (Bool) -> must be rejected for Int return
    bool_ret.write_local(1, 1);
    const std::array<std::uint64_t, 2> bool_types{kTypeInt, kTypeBool};
    if (!Check(
            !TranslatePackedFunction({bool_ret.position(), 8, 1, 0, bool_ret.data(), 1, bool_types})
                 .has_value(),
            "Returning Bool local should be rejected when return_raw_type is Int")) {
        return false;
    }

    // Reject reading a local initialized only inside a then-only if branch.
    BitWriter uninit_if;
    uninit_if.write_opcode(22); // JMPF local0, after_if
    uninit_if.write_local(1, 0);
    const std::uint32_t after_patch = uninit_if.position();
    uninit_if.write_bits(8, 0);
    uninit_if.write_opcode(13); // ASSIGN local1, 42
    uninit_if.write_local(1, 1);
    uninit_if.write_int(42);
    uninit_if.patch_bits(after_patch, 8, uninit_if.position());
    uninit_if.write_opcode(26); // RETURN local1 (not initialized on false path!)
    uninit_if.write_local(1, 1);
    const std::array<std::uint64_t, 2> two_ints{kTypeInt, kTypeInt};
    if (!Check(
            !TranslatePackedFunction({uninit_if.position(), 8, 1, 0, uninit_if.data(), 1, two_ints})
                 .has_value(),
            "Reading local initialized only in then-branch should be rejected")) {
        return false;
    }

    return true;
}

bool TestHostCallbacks() {
    constexpr std::array<std::uint8_t, 95> kGuest = {
        0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0a, 0x02, 0x60, 0x00, 0x01,
        0x7f, 0x60, 0x01, 0x7f, 0x01, 0x7f, 0x02, 0x2b, 0x02, 0x03, 0x65, 0x6e, 0x76, 0x10,
        0x68, 0x6f, 0x73, 0x74, 0x5f, 0x6e, 0x61, 0x74, 0x69, 0x76, 0x65, 0x5f, 0x72, 0x65,
        0x61, 0x64, 0x00, 0x00, 0x03, 0x65, 0x6e, 0x76, 0x0c, 0x68, 0x6f, 0x73, 0x74, 0x5f,
        0x77, 0x61, 0x69, 0x74, 0x5f, 0x6d, 0x73, 0x00, 0x01, 0x03, 0x02, 0x01, 0x01, 0x07,
        0x07, 0x01, 0x03, 0x72, 0x75, 0x6e, 0x00, 0x02, 0x0a, 0x0f, 0x01, 0x0d, 0x00, 0x10,
        0x00, 0x41, 0x96, 0x01, 0x10, 0x01, 0x1a, 0x20, 0x00, 0x6a, 0x0b};

    const PreparedGuest guest(kGuest);

    struct HostState {
        bool allow_wait{true};
        int32_t waited_ms{0};
    } state;

    PreparedGuest::HostCallbacks ok_cb{};
    ok_cb.user_data = &state;
    ok_cb.native_read = [](void *, int32_t *out) -> bool {
        *out = 100;
        return true;
    };
    ok_cb.wait_ms = [](void *ud, int32_t ms) -> bool {
        auto *s = static_cast<HostState *>(ud);
        s->waited_ms = ms;
        return s->allow_wait;
    };

    if (!Check(guest.invokeWithHost(16, ok_cb) == 116, "Host callback guest(16) == 116") ||
        !Check(state.waited_ms == 150, "Host callback waited 150 ms")) {
        return false;
    }

    state.allow_wait = false;
    bool trapped = false;
    try {
        (void)guest.invokeWithHost(16, ok_cb);
    } catch (const std::exception &) {
        trapped = true;
    }
    if (!Check(trapped, "Cancelled wait_ms should trap guest")) {
        return false;
    }

    constexpr std::array<std::uint8_t, 198> kEngineGuest = {
        0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x16, 0x04, 0x60, 0x02, 0x7f, 0x7f,
        0x01, 0x7d, 0x60, 0x01, 0x7f, 0x01, 0x7d, 0x60, 0x02, 0x7f, 0x7f, 0x00, 0x60, 0x01, 0x7f,
        0x01, 0x7f, 0x02, 0x47, 0x03, 0x03, 0x65, 0x6e, 0x76, 0x14, 0x68, 0x6f, 0x73, 0x74, 0x5f,
        0x67, 0x65, 0x74, 0x5f, 0x61, 0x63, 0x74, 0x6f, 0x72, 0x5f, 0x76, 0x61, 0x6c, 0x75, 0x65,
        0x00, 0x00, 0x03, 0x65, 0x6e, 0x76, 0x12, 0x68, 0x6f, 0x73, 0x74, 0x5f, 0x67, 0x65, 0x74,
        0x5f, 0x72, 0x65, 0x66, 0x5f, 0x70, 0x6f, 0x73, 0x5f, 0x7a, 0x00, 0x01, 0x03, 0x65, 0x6e,
        0x76, 0x0b, 0x68, 0x6f, 0x73, 0x74, 0x5f, 0x6e, 0x6f, 0x74, 0x69, 0x66, 0x79, 0x00, 0x02,
        0x03, 0x02, 0x01, 0x03, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x10, 0x02, 0x06, 0x6d, 0x65,
        0x6d, 0x6f, 0x72, 0x79, 0x02, 0x00, 0x03, 0x72, 0x75, 0x6e, 0x00, 0x03, 0x0a, 0x1a, 0x01,
        0x18, 0x00, 0x41, 0x00, 0x41, 0x02, 0x10, 0x02, 0x41, 0x14, 0x41, 0x18, 0x10, 0x00, 0x41,
        0x14, 0x10, 0x01, 0x92, 0xfc, 0x00, 0x20, 0x00, 0x6a, 0x0b, 0x0b, 0x08, 0x01, 0x00, 0x41,
        0x00, 0x0b, 0x02, 0x6f, 0x6b, 0x00, 0x1a, 0x04, 0x6e, 0x61, 0x6d, 0x65, 0x01, 0x13, 0x03,
        0x00, 0x02, 0x61, 0x76, 0x01, 0x04, 0x70, 0x6f, 0x73, 0x7a, 0x02, 0x06, 0x6e, 0x6f, 0x74,
        0x69, 0x66, 0x79};

    struct EngineState {
        std::string notified;
        bool allow_av{true};
    } eng_state;

    const PreparedGuest eng_guest(kEngineGuest);
    PreparedGuest::HostCallbacks eng_cb{};
    eng_cb.user_data = &eng_state;
    eng_cb.notify = [](void *ud, const char *msg, size_t len) {
        static_cast<EngineState *>(ud)->notified.assign(msg, len);
    };
    eng_cb.get_actor_value = [](void *ud, uint32_t form_id, uint32_t av_index, float *out) -> bool {
        if (!static_cast<EngineState *>(ud)->allow_av || form_id != 0x14 || av_index != 24) {
            return false;
        }
        *out = 100.0f;
        return true;
    };
    eng_cb.get_ref_pos_z = [](void *, uint32_t form_id, float *out) -> bool {
        if (form_id != 0x14) {
            return false;
        }
        *out = -25.0f;
        return true;
    };

    if (!Check(eng_guest.invokeWithHost(16, eng_cb) == 91 && eng_state.notified == "ok",
               "Engine host callbacks (av + pos_z + notify) mismatch")) {
        return false;
    }

    eng_state.allow_av = false;
    bool av_trapped = false;
    try {
        (void)eng_guest.invokeWithHost(16, eng_cb);
    } catch (const std::exception &) {
        av_trapped = true;
    }
    return Check(av_trapped, "Failed get_actor_value should trap guest");
}

bool TestLatentLowering() {
    alignas(8) static constexpr char kUtility[] = "Utility";
    alignas(8) static constexpr char kWait[] = "Wait";

    BitWriter bw;
    bw.write_opcode(5); // IMUL acc(1), x(0), 3
    bw.write_local(2, 1);
    bw.write_local(2, 0);
    bw.write_int(3);

    bw.write_opcode(25); // CALLSTATIC Utility.Wait(5.0f)
    bw.write_bits(9, 1);
    bw.write_string(kUtility);
    bw.write_string(kWait);
    bw.write_none();
    bw.write_float(5.0f);

    bw.write_opcode(1); // IADD temp(2), acc(1), 7
    bw.write_local(2, 2);
    bw.write_local(2, 1);
    bw.write_int(7);

    bw.write_opcode(26); // RETURN temp(2)
    bw.write_local(2, 2);

    const std::array<std::uint64_t, 3> types{kTypeInt, kTypeInt, kTypeInt};
    std::string reason;
    const auto plan = skyrim_wasm::runtime::TranslateLatentFunction(
        {bw.position(), 8, 2, 0, bw.data(), 1, types, kTypeInt}, &reason);
    if (!Check(plan.has_value(), "TranslateLatentFunction should succeed")) {
        return false;
    }
    if (!Check(plan->wait_seconds == 5.0f, "LatentPlan wait_seconds == 5.0f")) {
        return false;
    }

    const PreparedGuest s1(plan->stage1_wasm);
    const PreparedGuest s2(plan->stage2_wasm);
    const std::int32_t acc = s1.invoke(16);
    const std::int32_t final_val = s2.invoke(acc);
#ifdef SKYRIM_RUST_COMPILER
    const auto rust = skyrim_wasm::runtime::TranslateRustResumable(
        {bw.position(), 8, 2, 0, bw.data(), 1, types, kTypeInt});
    if (!Check(rust.has_value(), "Rust Wait should translate")) {
        return false;
    }
    PreparedGuest::HostCallbacks callbacks{};
    callbacks.suspend_call = [](void *, bool is_static, std::int32_t, std::uint32_t,
                                const char *cls, std::size_t cls_len, const char *name,
                                std::size_t name_len,
                                std::span<const PreparedGuest::NativeArg> args,
                                PreparedGuest::ScalarKind kind, std::int32_t dst) -> bool {
        return is_static && std::string_view(cls, cls_len) == "Utility" &&
               std::string_view(name, name_len) == "Wait" && dst == -1 &&
               kind == PreparedGuest::ScalarKind::None && args.size() == 1 &&
               args[0].kind == PreparedGuest::NativeArg::Kind::Float &&
               args[0].raw_bits == 0x40a00000;
    };
    const PreparedGuest guest(rust->wasm);
    std::vector<std::uint8_t> snapshot;
    const PreparedGuest::ScalarValue input{PreparedGuest::ScalarKind::Int, 16};
    PreparedGuest::ScalarValue result{};
    const auto paused =
        guest.invokeResumableStep(snapshot, rust->state_ptr, {&input, 1}, -1, nullptr,
                                  PreparedGuest::ScalarKind::Int, result, &callbacks);
    if (!Check(paused == 1, "Rust Wait should suspend")) {
        return false;
    }
    const auto done = guest.invokeResumableStep(snapshot, rust->state_ptr, {}, -1, nullptr,
                                                PreparedGuest::ScalarKind::Int, result, &callbacks);
    if (!Check(done == 0 && static_cast<std::int32_t>(result.raw_bits) == final_val,
               "Rust Wait retained local mismatch")) {
        return false;
    }
#endif
    return Check(acc == 48 && final_val == 55, "S6 stage1(16)==48 and stage2(48)==55");
}

bool TestIntComparisonsWraparound() {
    auto compile_op = [](std::uint8_t opcode) -> std::optional<std::vector<std::uint8_t>> {
        BitWriter bw;
        bw.write_opcode(opcode); // CMP_* out(2), a(0), b(1)
        bw.write_local(2, 2);
        bw.write_local(2, 0);
        bw.write_local(2, 1);
        bw.write_opcode(26); // RETURN out(2)
        bw.write_local(2, 2);

        const std::array<std::uint64_t, 3> types{kTypeInt, kTypeInt, kTypeBool};
        std::string reason;
        return TranslatePackedFunction({bw.position(), 8, 2, 0, bw.data(), 2, types, kTypeBool},
                                       &reason);
    };

    const auto wasm_lt = compile_op(16);
    const auto wasm_lte = compile_op(17);
    const auto wasm_gt = compile_op(18);
    const auto wasm_gte = compile_op(19);
    if (!Check(wasm_lt.has_value() && wasm_lte.has_value() && wasm_gt.has_value() &&
                   wasm_gte.has_value(),
               "Integer comparison ops should translate")) {
        return false;
    }

    const std::int32_t max_i32 = std::numeric_limits<std::int32_t>::max();
    const std::int32_t min_i32 = std::numeric_limits<std::int32_t>::min();

    struct Case {
        std::int32_t a;
        std::int32_t b;
    };

    const Case cases[] = {
        {5, 10},       {10, 5},       {0, 0},       {max_i32, max_i32}, {min_i32, min_i32},
        {max_i32, -1}, {-1, max_i32}, {min_i32, 1}, {1, min_i32},
    };

    for (const auto &c : cases) {
        const std::array<wasmtime_val_t, 2> args{I32Val(c.a), I32Val(c.b)};
        const auto diff = static_cast<std::int32_t>(static_cast<std::uint32_t>(c.a) -
                                                    static_cast<std::uint32_t>(c.b));
        const std::int32_t expected_lt = diff < 0 ? 1 : 0;
        const std::int32_t expected_lte = diff <= 0 ? 1 : 0;
        const std::int32_t expected_gt = diff > 0 ? 1 : 0;
        const std::int32_t expected_gte = diff >= 0 ? 1 : 0;

        if (!Check(InvokeWasm(*wasm_lt, args).of.i32 == expected_lt,
                   "CMP_LT wraparound mismatch") ||
            !Check(InvokeWasm(*wasm_lte, args).of.i32 == expected_lte,
                   "CMP_LTE wraparound mismatch") ||
            !Check(InvokeWasm(*wasm_gt, args).of.i32 == expected_gt,
                   "CMP_GT wraparound mismatch") ||
            !Check(InvokeWasm(*wasm_gte, args).of.i32 == expected_gte,
                   "CMP_GTE wraparound mismatch")) {
            return false;
        }
    }
    return true;
}

bool TestCastNopAndEarlyReturn() {
    // Int param(0), Float param(1), Bool param(2); locals: Float f(3), Int i(4), Bool b(5),
    // Int out(6)
    BitWriter bw;
    bw.write_opcode(0); // NOP

    bw.write_opcode(14); // CAST b(5), param(0) (Int -> Bool)
    bw.write_local(3, 5);
    bw.write_local(3, 0);

    bw.write_opcode(22); // JMPF b(5), after_early
    bw.write_local(3, 5);
    const std::uint32_t early_patch = bw.position();
    bw.write_bits(10, 0);

    bw.write_opcode(14); // CAST f(3), param(0) (Int -> Float)
    bw.write_local(3, 3);
    bw.write_local(3, 0);
    bw.write_opcode(2); // FADD f(3), f(3), param(1)
    bw.write_local(3, 3);
    bw.write_local(3, 3);
    bw.write_local(3, 1);
    bw.write_opcode(14); // CAST out(6), f(3) (Float -> Int)
    bw.write_local(3, 6);
    bw.write_local(3, 3);
    bw.write_opcode(26); // early RETURN out(6)
    bw.write_local(3, 6);

    const std::uint32_t after_early = bw.position();
    bw.patch_bits(early_patch, 10, after_early);

    bw.write_opcode(14); // CAST b(5), param(1) (Float -> Bool)
    bw.write_local(3, 5);
    bw.write_local(3, 1);
    bw.write_opcode(14); // CAST i(4), param(2) (Bool -> Int)
    bw.write_local(3, 4);
    bw.write_local(3, 2);
    bw.write_opcode(14); // CAST out(6), b(5) (Bool -> Int)
    bw.write_local(3, 6);
    bw.write_local(3, 5);
    bw.write_opcode(1); // IADD out(6), out(6), i(4)
    bw.write_local(3, 6);
    bw.write_local(3, 6);
    bw.write_local(3, 4);
    bw.write_opcode(26); // RETURN out(6)
    bw.write_local(3, 6);

    const std::array<std::uint64_t, 7> types{kTypeInt, kTypeFloat, kTypeBool, kTypeFloat,
                                             kTypeInt, kTypeBool,  kTypeInt};
    std::string reason;
    const auto wasm =
        TranslatePackedFunction({bw.position(), 10, 3, 0, bw.data(), 3, types, kTypeInt}, &reason);
    if (!Check(wasm.has_value(), "NOP, CAST, and early RETURN should translate")) {
        return false;
    }

    auto call = [&](std::int32_t a, float f, bool b) -> std::int32_t {
        const std::array<wasmtime_val_t, 3> args{I32Val(a), F32Val(f), I32Val(b ? 1 : 0)};
        return InvokeWasm(*wasm, args).of.i32;
    };

    // a != 0 takes early return: trunc(float(a) + f)
    if (!Check(call(3, 1.75f, false) == 4 && call(-4, 1.5f, true) == -2,
               "CAST Int<->Float + early RETURN mismatch")) {
        return false;
    }
    // a == 0 falls through: (f != 0.0f ? 1 : 0) + (b ? 1 : 0)
    return Check(call(0, 0.0f, false) == 0 && call(0, -0.0f, true) == 1 && call(0, 2.5f, true) == 2,
                 "CAST Float/Bool->Int/Bool mismatch");
}

bool TestVoidReturnAndUnusedLocals() {
    // Int param(0), unused String local(1), ::nonevar(2)
    BitWriter bw;
    bw.write_opcode(21); // JMPT param(0), end
    bw.write_local(2, 0);
    const std::uint32_t jmp_patch = bw.position();
    bw.write_bits(10, 0);
    bw.write_opcode(26); // early RETURN None
    bw.write_none();

    const std::uint32_t end_pos = bw.position();
    bw.patch_bits(jmp_patch, 10, end_pos);
    bw.write_opcode(26); // RETURN ::nonevar(2)
    bw.write_local(2, 2);

    const std::array<std::uint64_t, 3> types{kTypeInt, kTypeString, 0};
    std::string reason;
    const auto wasm =
        TranslatePackedFunction({bw.position(), 10, 2, 0, bw.data(), 1, types, 0}, &reason);
    if (!Check(wasm.has_value(), "Void return with unused non-scalar locals should translate")) {
        return false;
    }

    const PreparedGuest guest(*wasm);
    const PreparedGuest::ScalarValue arg{PreparedGuest::ScalarKind::Int, 1};
    const auto res = guest.invokeScalarTimed(std::span<const PreparedGuest::ScalarValue>{&arg, 1},
                                             PreparedGuest::ScalarKind::None);
    return Check(res.value.kind == PreparedGuest::ScalarKind::None && res.value.raw_bits == 0,
                 "Void return result mismatch");
}

bool TestImplicitVoidReturnAndEndJump() {
    std::string reason;
    const auto empty_wasm = TranslatePackedFunction(
        {0, 1, 1, 0, nullptr, 0, std::span<const std::uint64_t>{}, 0}, &reason);
    if (!Check(empty_wasm.has_value(),
               ("Empty void function should translate: " + reason).c_str())) {
        return false;
    }

    // Void function with JMPF targeting num_instruction_bits and no trailing RETURN.
    BitWriter bw;
    bw.write_opcode(22); // JMPF param(0), end
    bw.write_local(2, 0);
    const std::uint32_t jmp_patch = bw.position();
    bw.write_bits(10, 0);
    bw.write_opcode(1); // IADD local(1), param(0), 1
    bw.write_local(2, 1);
    bw.write_local(2, 0);
    bw.write_int(1);
    const std::uint32_t end_pos = bw.position();
    bw.patch_bits(jmp_patch, 10, end_pos);

    const std::array<std::uint64_t, 2> types{kTypeInt, kTypeInt};
    const auto wasm = TranslatePackedFunction({end_pos, 10, 2, 0, bw.data(), 1, types, 0}, &reason);
    if (!Check(wasm.has_value(), "Void function with end-target jump should translate")) {
        return false;
    }

    const PreparedGuest guest(*wasm);
    const PreparedGuest::ScalarValue arg{PreparedGuest::ScalarKind::Int, 1};
    const auto res = guest.invokeScalarTimed(std::span<const PreparedGuest::ScalarValue>{&arg, 1},
                                             PreparedGuest::ScalarKind::None);
    if (!Check(res.value.kind == PreparedGuest::ScalarKind::None && res.value.raw_bits == 0,
               "Implicit void return result mismatch")) {
        return false;
    }

    // Non-void function with end-target jump synthesizes default return; without trailing RETURN is
    // rejected.
    std::string int_reason;
    const auto int_wasm =
        TranslatePackedFunction({end_pos, 10, 2, 0, bw.data(), 1, types, kTypeInt}, &int_reason);
    if (!Check(
            int_wasm.has_value(),
            ("Non-void function with end-target jump should translate: " + int_reason).c_str())) {
        return false;
    }

    BitWriter bw_no_ret;
    bw_no_ret.write_opcode(1); // IADD local(1), param(0), 1
    bw_no_ret.write_local(2, 1);
    bw_no_ret.write_local(2, 0);
    bw_no_ret.write_int(1);
    std::string no_ret_reason;
    const auto no_ret_wasm = TranslatePackedFunction(
        {bw_no_ret.position(), 10, 2, 0, bw_no_ret.data(), 1, types, kTypeInt}, &no_ret_reason);
    return Check(
        !no_ret_wasm.has_value() && no_ret_reason == "last instruction is not RETURN",
        ("Non-void function without trailing RETURN must be rejected: " + no_ret_reason).c_str());
}

bool TestSelfCallMethodRoutes() {
    alignas(4) static constexpr char kSelfStr[] = "self";
    alignas(4) static constexpr char kGetValueStr[] = "GetValue";
    alignas(4) static constexpr char kIsStageDoneStr[] = "IsStageDone";
    alignas(4) static constexpr char kGetActorValueStr[] = "GetActorValue";
    alignas(4) static constexpr char kHealthStr[] = "Health";
    alignas(4) static constexpr char kGetPosZStr[] = "GetPositionZ";

    PreparedGuest::HostCallbacks cb{};
    cb.get_self_form_id = [](void *, std::uint32_t *out) -> bool {
        *out = 0x1234U;
        return true;
    };
    cb.read_global_f32 = [](void *, std::uint32_t form_id, float *out) -> bool {
        if (form_id == 0x1234U) {
            *out = 42.75f;
            return true;
        }
        if (form_id == 0x5678U) {
            *out = 7.5f;
            return true;
        }
        return false;
    };
    cb.is_quest_stage_done = [](void *, std::uint32_t form_id, std::int32_t stage,
                                bool *out) -> bool {
        *out = (form_id == 0x1234U && stage == 20);
        return form_id == 0x1234U;
    };
    cb.get_actor_value = [](void *, std::uint32_t form_id, std::uint32_t av, float *out) -> bool {
        *out = (form_id == 0x1234U && av == 24U) ? 100.5f : 0.0f;
        return form_id == 0x1234U && av == 24U;
    };
    cb.get_ref_pos_z = [](void *, std::uint32_t form_id, float *out) -> bool {
        *out = (form_id == 0x1234U) ? -143.25f : 0.0f;
        return form_id == 0x1234U;
    };
    cb.get_member_form_id = [](void *, std::uint32_t member_idx, std::uint32_t *out) -> bool {
        if (member_idx == 22U) {
            *out = 0x5678U;
            return true;
        }
        if (member_idx == 13U) {
            *out = 0x9ABCU;
            return true;
        }
        if (member_idx == 2U) {
            *out = 0xDEF0U;
            return true;
        }
        return false;
    };
    cb.is_quest_completed = [](void *, std::uint32_t form_id, bool *out) -> bool {
        *out = (form_id == 0x9ABCU);
        return form_id == 0x9ABCU;
    };
    cb.is_actor_on_mount = [](void *, std::uint32_t form_id, bool *out) -> bool {
        *out = false;
        return form_id == 0xDEF0U;
    };

    std::string reason;
    // 1. GlobalVariable.GetValueInt: CALLMETHOD self, "GetValue", temp0(0); CAST out(1), temp0;
    // RETURN
    {
        BitWriter bw;
        bw.write_opcode(23); // CALLMETHOD
        bw.write_bits(9, 0);
        bw.write_string(kGetValueStr);
        bw.write_string(kSelfStr);
        bw.write_local(2, 0);
        bw.write_opcode(14); // CAST out(1), temp0(0)
        bw.write_local(2, 1);
        bw.write_local(2, 0);
        bw.write_opcode(26); // RETURN out(1)
        bw.write_local(2, 1);
        const std::array<std::uint64_t, 2> types{kTypeFloat, kTypeInt};
        const auto wasm = TranslatePackedFunction(
            {bw.position(), 10, 2, 0, bw.data(), 0, types, kTypeInt, "GlobalVariable"}, &reason);
        if (!Check(wasm.has_value(), "GlobalVariable.GetValueInt should translate")) {
            return false;
        }
        const PreparedGuest guest(*wasm);
        const auto res = guest.invokeScalarTimed({}, PreparedGuest::ScalarKind::Int, &cb);
        if (!Check(static_cast<std::int32_t>(res.value.raw_bits) == 42,
                   "GlobalVariable.GetValueInt result mismatch")) {
            return false;
        }
    }

    // 2. Quest.GetStageDone: CALLMETHOD "IsStageDone", mem(0) [self], out(1), param(0); RETURN
    {
        BitWriter bw;
        bw.write_opcode(23);
        bw.write_bits(9, 1);
        bw.write_string(kIsStageDoneStr);
        bw.write_member(2, 0);
        bw.write_local(2, 1);
        bw.write_local(2, 0);
        bw.write_opcode(26);
        bw.write_local(2, 1);
        const std::array<std::uint64_t, 2> types{kTypeInt, kTypeBool};
        const PackedFunctionView view{bw.position(), 10,        2,      2, bw.data(), 1,
                                      types,         kTypeBool, "Quest"};
        const auto wasm = TranslatePackedFunction(view, &reason);
        if (!Check(wasm.has_value(), "Quest.GetStageDone should translate")) {
            return false;
        }
        const PreparedGuest guest(*wasm);
        const PreparedGuest::ScalarValue s20{PreparedGuest::ScalarKind::Int, 20};
        const PreparedGuest::ScalarValue s10{PreparedGuest::ScalarKind::Int, 10};
        const auto r20 = guest.invokeScalarTimed({&s20, 1}, PreparedGuest::ScalarKind::Bool, &cb);
        const auto r10 = guest.invokeScalarTimed({&s10, 1}, PreparedGuest::ScalarKind::Bool, &cb);
#ifdef SKYRIM_RUST_COMPILER
        const auto rust = skyrim_wasm::runtime::TranslateRustScalar(view);
        if (!Check(rust.has_value(), "Rust Quest.IsStageDone should translate")) {
            return false;
        }
        const PreparedGuest compiled(*rust);
        for (const auto &stage : {s10, s20}) {
            const auto result =
                compiled.invokeScalarTimed({&stage, 1}, PreparedGuest::ScalarKind::Bool, &cb);
            if (!Check(result.value.raw_bits == (stage.raw_bits == 20 ? 1U : 0U),
                       "Rust stage mismatch")) {
                return false;
            }
        }
#endif
        if (!Check(r20.value.raw_bits == 1 && r10.value.raw_bits == 0,
                   "Quest.GetStageDone result mismatch")) {
            return false;
        }
    }

    // 3. Actor.GetActorValue("Health") and ObjectReference.GetPositionZ()
    {
        BitWriter bw;
        bw.write_opcode(23);
        bw.write_bits(9, 1);
        bw.write_string(kGetActorValueStr);
        bw.write_string(kSelfStr);
        bw.write_local(2, 0);
        bw.write_string(kHealthStr);
        bw.write_opcode(23);
        bw.write_bits(9, 0);
        bw.write_string(kGetPosZStr);
        bw.write_string(kSelfStr);
        bw.write_local(2, 1);
        bw.write_opcode(2); // FADD out(2), local(0), local(1)
        bw.write_local(2, 2);
        bw.write_local(2, 0);
        bw.write_local(2, 1);
        bw.write_opcode(26);
        bw.write_local(2, 2);
        const std::array<std::uint64_t, 3> types{kTypeFloat, kTypeFloat, kTypeFloat};
        const auto wasm = TranslatePackedFunction(
            {bw.position(), 10, 2, 0, bw.data(), 0, types, kTypeFloat, "Actor"}, &reason);
        if (!Check(wasm.has_value(), "Actor.GetActorValue + GetPositionZ should translate")) {
            return false;
        }
        const PreparedGuest guest(*wasm);
        const auto res = guest.invokeScalarTimed({}, PreparedGuest::ScalarKind::Float, &cb);
        float out_f = 0.0f;
        std::memcpy(&out_f, &res.value.raw_bits, sizeof(out_f));
        if (!Check(std::fabs(out_f - (100.5f - 143.25f)) < 0.001f,
                   "Actor.GetActorValue + GetPositionZ result mismatch")) {
            return false;
        }
    }

    // 4. Member object receiver mem(k) calls across GlobalVariable/Quest/Actor
    {
        alignas(4) static constexpr char kGetValueIntStr[] = "GetValueInt";
        alignas(4) static constexpr char kIsCompletedStr[] = "IsCompleted";
        alignas(4) static constexpr char kIsOnMountStr[] = "IsOnMount";

        BitWriter bw;
        bw.write_opcode(23); // CALLMETHOD "GetValueInt", mem(22), loc(0)
        bw.write_bits(9, 0);
        bw.write_string(kGetValueIntStr);
        bw.write_member(5, 22);
        bw.write_local(2, 0);
        bw.write_opcode(23); // CALLMETHOD "IsCompleted", mem(13), loc(1)
        bw.write_bits(9, 0);
        bw.write_string(kIsCompletedStr);
        bw.write_member(5, 13);
        bw.write_local(2, 1);
        bw.write_opcode(23); // CALLMETHOD "IsOnMount", mem(2), loc(2)
        bw.write_bits(9, 0);
        bw.write_string(kIsOnMountStr);
        bw.write_member(5, 2);
        bw.write_local(2, 2);
        bw.write_opcode(14); // CAST loc(3), loc(1)
        bw.write_local(2, 3);
        bw.write_local(2, 1);
        bw.write_opcode(1); // IADD loc(0), loc(0), loc(3)
        bw.write_local(2, 0);
        bw.write_local(2, 0);
        bw.write_local(2, 3);
        bw.write_opcode(14); // CAST loc(3), loc(2)
        bw.write_local(2, 3);
        bw.write_local(2, 2);
        bw.write_opcode(1); // IADD loc(0), loc(0), loc(3)
        bw.write_local(2, 0);
        bw.write_local(2, 0);
        bw.write_local(2, 3);
        bw.write_opcode(26); // RETURN loc(0)
        bw.write_local(2, 0);

        const std::array<std::uint64_t, 4> types{kTypeInt, kTypeBool, kTypeBool, kTypeInt};
        const auto wasm = TranslatePackedFunction(
            {bw.position(), 10, 2, 5, bw.data(), 0, types, kTypeInt, "Survival_MainScript"},
            &reason);
        if (!Check(wasm.has_value(), "Member receiver CALLMETHOD routes should translate")) {
            return false;
        }
        const PreparedGuest guest(*wasm);
        const auto res = guest.invokeScalarTimed({}, PreparedGuest::ScalarKind::Int, &cb);
        if (!Check(static_cast<std::int32_t>(res.value.raw_bits) == 8,
                   "Member receiver CALLMETHOD result mismatch")) {
            return false;
        }
    }

    return true;
}

bool TestScalarMembersAndPropGet() {
    alignas(4) static constexpr char kPropStr[] = "MyIntProp";
    alignas(4) static constexpr char kStartStr[] = "Start";

    std::int32_t member_slot = 10;
    bool quest_started = false;
    PreparedGuest::HostCallbacks cb{};
    cb.user_data = &member_slot;
    cb.read_member_i32 = [](void *ud, std::uint32_t idx, std::int32_t *out) -> bool {
        if (idx != 2U) {
            return false;
        }
        *out = *static_cast<const std::int32_t *>(ud);
        return true;
    };
    cb.write_member_i32 = [](void *ud, std::uint32_t idx, std::int32_t val) -> bool {
        if (idx != 2U) {
            return false;
        }
        *static_cast<std::int32_t *>(ud) = val;
        return true;
    };
    cb.prop_get_i32 = [](void *, std::uint32_t obj_form_id, std::uint32_t prop_hash,
                         std::int32_t *out) -> bool {
        if (obj_form_id != 0U || prop_hash == 0U) {
            return false;
        }
        *out = 5;
        return true;
    };
    cb.get_member_form_id = [](void *, std::uint32_t idx, std::uint32_t *out) -> bool {
        *out = (idx == 4U) ? 0x1111U : 0U;
        return idx == 4U;
    };
    cb.start_quest = [](void *, std::uint32_t form_id, bool *out) -> bool {
        *out = (form_id == 0x1111U);
        return form_id == 0x1111U;
    };

#ifdef SKYRIM_RUST_COMPILER
    {
        BitWriter prop;
        prop.write_opcode(28);
        prop.write_string(kPropStr);
        prop.write_member(2, 0);
        prop.write_local(1, 0);
        prop.write_opcode(26);
        prop.write_local(1, 0);
        const std::array<std::uint64_t, 1> types{kTypeInt};
        const PackedFunctionView view{prop.position(), 8, 1, 2, prop.data(), 0, types};
        const auto rust = skyrim_wasm::runtime::TranslateRustScalar(view);
        const auto reference = TranslatePackedFunction(view);
        if (!Check(rust && reference, "Rust scalar property read should translate")) {
            return false;
        }

        for (const auto *bytes : {&*rust, &*reference}) {
            const PreparedGuest guest(*bytes);
            const auto result = guest.invokeScalarTimed({}, PreparedGuest::ScalarKind::Int, &cb);
            if (!Check(result.value.raw_bits == 5, "Self property result mismatch")) {
                return false;
            }
        }
    }
#endif

    // ASSIGN mem(2), param(0); PROPGET "MyIntProp", mem(0), loc(1); CALLMETHOD "Start", mem(4),
    // loc(2); IADD loc(1), mem(2), loc(1); RETURN loc(1)
    BitWriter bw;
    bw.write_opcode(13); // ASSIGN mem(2), param(0)
    bw.write_member(3, 2);
    bw.write_local(2, 0);
    bw.write_opcode(28); // PROPGET "MyIntProp", mem(0), loc(1)
    bw.write_string(kPropStr);
    bw.write_member(3, 0);
    bw.write_local(2, 1);
    bw.write_opcode(23); // CALLMETHOD "Start", mem(4), loc(2)
    bw.write_bits(9, 0);
    bw.write_string(kStartStr);
    bw.write_member(3, 4);
    bw.write_local(2, 2);
    bw.write_opcode(1); // IADD loc(1), mem(2), loc(1)
    bw.write_local(2, 1);
    bw.write_member(3, 2);
    bw.write_local(2, 1);
    bw.write_opcode(26); // RETURN loc(1)
    bw.write_local(2, 1);

    const std::array<std::uint64_t, 3> types{kTypeInt, kTypeInt, kTypeBool};
    std::string reason;
    const auto wasm = TranslatePackedFunction(
        {bw.position(), 10, 2, 3, bw.data(), 1, types, kTypeInt, "SWM_SLT_TestEffect"}, &reason);
    if (!Check(wasm.has_value(),
               ("Scalar member + PROPGET + Quest.Start should translate: " + reason).c_str())) {
        return false;
    }

    const PreparedGuest guest(*wasm);
    const PreparedGuest::ScalarValue arg{PreparedGuest::ScalarKind::Int, 37};
    const auto res = guest.invokeScalarTimed({&arg, 1}, PreparedGuest::ScalarKind::Int, &cb);
    (void)quest_started;
    return Check(member_slot == 37 && static_cast<std::int32_t>(res.value.raw_bits) == 42,
                 "Scalar member + PROPGET + Quest.Start result mismatch");
}

bool TestGenericNativeCallFallback() {
    struct MockState {
        bool saw_static_ini{false};
        bool saw_static_trace{false};
        bool saw_method_self{false};
        bool saw_method_member{false};
        std::int32_t trace_arg1{-1};
    } state;

    PreparedGuest::HostCallbacks cb{};
    cb.user_data = &state;
    cb.call_native_static =
        [](void *user_data, const char *class_name, size_t class_len, const char *fn_name,
           size_t fn_len, std::span<const PreparedGuest::NativeArg> args,
           PreparedGuest::ScalarKind ret_kind, std::uint32_t *out_raw_bits) -> bool {
        auto *st = static_cast<MockState *>(user_data);
        const std::string_view cls(class_name, class_len);
        const std::string_view fn(fn_name, fn_len);
        if (cls == "Utility" && fn == "GetINIFloat" && args.size() == 1 &&
            args[0].kind == PreparedGuest::NativeArg::Kind::String &&
            std::string_view(args[0].str_ptr, args[0].str_len) == "fMaxTime" &&
            ret_kind == PreparedGuest::ScalarKind::Float) {
            st->saw_static_ini = true;
            const float val = 12.5f;
            std::memcpy(out_raw_bits, &val, sizeof(val));
            return true;
        }
        if (cls == "Debug" && fn == "Trace" && args.size() == 2 &&
            args[0].kind == PreparedGuest::NativeArg::Kind::String &&
            std::string_view(args[0].str_ptr, args[0].str_len) == "hello" &&
            args[1].kind == PreparedGuest::NativeArg::Kind::Int &&
            ret_kind == PreparedGuest::ScalarKind::None) {
            st->saw_static_trace = true;
            st->trace_arg1 = static_cast<std::int32_t>(args[1].raw_bits);
            *out_raw_bits = 0;
            return true;
        }
        return false;
    };
    cb.call_native_method =
        [](void *user_data, std::int32_t receiver_kind, std::uint32_t member_index,
           const char *fn_name, size_t fn_len, std::span<const PreparedGuest::NativeArg> args,
           PreparedGuest::ScalarKind ret_kind, std::uint32_t *out_raw_bits) -> bool {
        auto *st = static_cast<MockState *>(user_data);
        const std::string_view fn(fn_name, fn_len);
        if (receiver_kind == 0 && fn == "RegisterForSingleUpdate" && args.size() == 1 &&
            args[0].kind == PreparedGuest::NativeArg::Kind::Float &&
            ret_kind == PreparedGuest::ScalarKind::None) {
            st->saw_method_self = true;
            *out_raw_bits = 0;
            return true;
        }
        if (receiver_kind == 1 && member_index == 2 && fn == "IsSneaking" && args.empty() &&
            ret_kind == PreparedGuest::ScalarKind::Bool) {
            st->saw_method_member = true;
            *out_raw_bits = 1;
            return true;
        }
        return false;
    };

    BitWriter bw;
    // CALLSTATIC Utility.GetINIFloat("fMaxTime") -> loc(1)
    bw.write_opcode(25);
    bw.write_bits(9, 1);
    bw.write_string("Utility");
    bw.write_string("GetINIFloat");
    bw.write_local(2, 1);
    bw.write_string("fMaxTime");

    // CALLSTATIC Debug.Trace("hello", loc(0)) -> none
    bw.write_opcode(25);
    bw.write_bits(9, 2);
    bw.write_string("Debug");
    bw.write_string("Trace");
    bw.write_none();
    bw.write_string("hello");
    bw.write_local(2, 0);

    // CALLMETHOD self.RegisterForSingleUpdate(1.5) -> none
    bw.write_opcode(23);
    bw.write_bits(9, 1);
    bw.write_string("RegisterForSingleUpdate");
    bw.write_member(3, 0);
    bw.write_none();
    bw.write_float(1.5f);

    // CALLMETHOD mem(2).IsSneaking() -> loc(2)
    bw.write_opcode(23);
    bw.write_bits(9, 0);
    bw.write_string("IsSneaking");
    bw.write_member(3, 2);
    bw.write_local(2, 2);

    // RETURN loc(1) (Float)
    bw.write_opcode(26);
    bw.write_local(2, 1);

    const std::array<std::uint64_t, 3> types{kTypeInt, kTypeFloat, kTypeBool};

    // Filter rejection check
    std::string reject_filter_reason;
    const auto rejected = TranslatePackedFunction(
        {bw.position(), 10, 2, 3, bw.data(), 1, types, kTypeFloat, "TestScript"},
        &reject_filter_reason,
        [](void *, const skyrim_wasm::runtime::NativeCallQuery &) -> bool { return false; });
    if (!Check(!rejected.has_value(), "NativeCallFilter returning false must reject")) {
        return false;
    }

    std::string reason;
    const auto wasm = TranslatePackedFunction(
        {bw.position(), 10, 2, 3, bw.data(), 1, types, kTypeFloat, "TestScript"}, &reason);
    if (!Check(wasm.has_value(),
               ("Generic native call fallback should translate: " + reason).c_str())) {
        return false;
    }

    const PreparedGuest guest(*wasm);
    const PreparedGuest::ScalarValue arg{PreparedGuest::ScalarKind::Int, 99};
    const auto res = guest.invokeScalarTimed({&arg, 1}, PreparedGuest::ScalarKind::Float, &cb);
    float ret_f = 0.0f;
    std::memcpy(&ret_f, &res.value.raw_bits, sizeof(ret_f));
    return Check(state.saw_static_ini && state.saw_static_trace && state.saw_method_self &&
                     state.saw_method_member && state.trace_arg1 == 99 && ret_f == 12.5f,
                 "Generic native call fallback execution mismatch");
}

bool TestStrCatMemberArgsAndCallParent() {
    struct MockState {
        std::string traced_msg;
        float ini_val{0.0f};
        bool saw_parent{false};
    } state;

    PreparedGuest::HostCallbacks cb{};
    cb.user_data = &state;
    cb.read_member_f32 = [](void *, std::uint32_t member_index, float *out_value) -> bool {
        if (member_index != 2 || out_value == nullptr) {
            return false;
        }
        *out_value = 3.25f;
        return true;
    };
    cb.call_native_static =
        [](void *user_data, const char *class_name, size_t class_len, const char *fn_name,
           size_t fn_len, std::span<const PreparedGuest::NativeArg> args,
           PreparedGuest::ScalarKind ret_kind, std::uint32_t *out_raw_bits) -> bool {
        auto *st = static_cast<MockState *>(user_data);
        const std::string_view cls(class_name, class_len);
        const std::string_view fn(fn_name, fn_len);
        if (cls == "Utility" && fn == "SetINIFloat" && args.size() == 2 &&
            args[0].kind == PreparedGuest::NativeArg::Kind::String &&
            args[1].kind == PreparedGuest::NativeArg::Kind::Float &&
            ret_kind == PreparedGuest::ScalarKind::None) {
            std::memcpy(&st->ini_val, &args[1].raw_bits, sizeof(float));
            *out_raw_bits = 0;
            return true;
        }
        if (cls == "Debug" && fn == "Trace" && args.size() == 2 &&
            args[0].kind == PreparedGuest::NativeArg::Kind::String &&
            ret_kind == PreparedGuest::ScalarKind::None) {
            st->traced_msg.assign(args[0].str_ptr, args[0].str_len);
            *out_raw_bits = 0;
            return true;
        }
        return false;
    };
    cb.call_native_method =
        [](void *user_data, std::int32_t receiver_kind, std::uint32_t, const char *fn_name,
           size_t fn_len, std::span<const PreparedGuest::NativeArg> args,
           PreparedGuest::ScalarKind ret_kind, std::uint32_t *out_raw_bits) -> bool {
        auto *st = static_cast<MockState *>(user_data);
        if (receiver_kind == 2 && std::string_view(fn_name, fn_len) == "ParentPing" &&
            args.empty() && ret_kind == PreparedGuest::ScalarKind::Int) {
            st->saw_parent = true;
            *out_raw_bits = 7;
            return true;
        }
        return false;
    };

#ifdef SKYRIM_RUST_COMPILER
    {
        BitWriter calls;
        calls.write_opcode(25);
        calls.write_bits(9, 2);
        calls.write_string("Debug");
        calls.write_string("Trace");
        calls.write_none();
        calls.write_string("probe");
        calls.write_int(0);
        calls.write_opcode(24);
        calls.write_bits(9, 0);
        calls.write_string("ParentPing");
        calls.write_local(1, 0);
        calls.write_opcode(26);
        calls.write_local(1, 0);
        const std::array<std::uint64_t, 1> slots{kTypeInt};
        const PackedFunctionView view{calls.position(), 8, 1, 0, calls.data(), 0, slots};
        const auto rust = skyrim_wasm::runtime::TranslateRustScalar(view);
        const auto reference = TranslatePackedFunction(view);
        if (!Check(rust && reference, "Static and parent calls should translate")) {
            return false;
        }
        for (const auto *bytes : {&*rust, &*reference}) {
            MockState observed{};
            auto callbacks = cb;
            callbacks.user_data = &observed;
            const PreparedGuest guest(*bytes);
            const auto result =
                guest.invokeScalarTimed({}, PreparedGuest::ScalarKind::Int, &callbacks);
            if (!Check(result.value.raw_bits == 7 && observed.saw_parent &&
                           observed.traced_msg == "probe",
                       "Static and parent callbacks mismatch")) {
                return false;
            }
        }
    }
#endif

    BitWriter bw;
    // CAST loc(1) = (string)loc(0)
    bw.write_opcode(14);
    bw.write_local(2, 1);
    bw.write_local(2, 0);

    // STRCAT loc(1) = "val=" + loc(1)
    bw.write_opcode(27);
    bw.write_local(2, 1);
    bw.write_string("val=");
    bw.write_local(2, 1);

    // CALLSTATIC Debug.Trace(loc(1), 0) -> none
    bw.write_opcode(25);
    bw.write_bits(9, 2);
    bw.write_string("Debug");
    bw.write_string("Trace");
    bw.write_none();
    bw.write_local(2, 1);
    bw.write_int(0);

    // CALLSTATIC Utility.SetINIFloat("fVal", mem(2)) -> none
    bw.write_opcode(25);
    bw.write_bits(9, 2);
    bw.write_string("Utility");
    bw.write_string("SetINIFloat");
    bw.write_none();
    bw.write_string("fVal");
    bw.write_member(3, 2);

    // CALLPARENT ParentPing() -> loc(3)
    bw.write_opcode(24);
    bw.write_bits(9, 0);
    bw.write_string("ParentPing");
    bw.write_local(2, 3);

    // RETURN loc(3)
    bw.write_opcode(26);
    bw.write_local(2, 3);

    constexpr std::uint64_t kTypeString = 2;
    const std::array<std::uint64_t, 4> types{kTypeInt, kTypeString, kTypeFloat, kTypeInt};
    const std::array<std::uint64_t, 1> mem_types{kTypeFloat};
    std::string reason;
    const auto wasm = TranslatePackedFunction(
        {bw.position(), 10, 2, 3, bw.data(), 1, types, kTypeInt, "ChildScript", mem_types},
        &reason);
    if (!Check(wasm.has_value(),
               ("STRCAT + mem(k) args + CALLPARENT should translate: " + reason).c_str())) {
        return false;
    }

    const PreparedGuest guest(*wasm);
    const PreparedGuest::ScalarValue arg{PreparedGuest::ScalarKind::Int, 42};
    const auto res = guest.invokeScalarTimed({&arg, 1}, PreparedGuest::ScalarKind::Int, &cb);
    return Check(state.traced_msg == "val=42" && state.ini_val == 3.25f && state.saw_parent &&
                     static_cast<std::int32_t>(res.value.raw_bits) == 7,
                 "STRCAT + mem(k) args + CALLPARENT execution mismatch");
}

bool TestStringPropGetAndMemberStringArg() {
    struct MockState {
        std::string combined;
        std::string ini_key;
    } state;

    PreparedGuest::HostCallbacks cb{};
    cb.user_data = &state;
    cb.prop_get_str = [](void *, std::uint32_t obj_form_id, std::uint32_t prop_hash, char *out_buf,
                         size_t out_cap, size_t *out_len) -> bool {
        if (obj_form_id != 0 || prop_hash == 0 || out_cap < 8) {
            return false;
        }
        const std::string_view val = "HUD Menu";
        std::memcpy(out_buf, val.data(), val.size());
        *out_len = val.size();
        return true;
    };
    cb.read_member_str = [](void *, std::uint32_t member_index, char *out_buf, size_t out_cap,
                            size_t *out_len) -> bool {
        if (member_index != 2 || out_cap < 8) {
            return false;
        }
        const std::string_view val = "fMyIni";
        std::memcpy(out_buf, val.data(), val.size());
        *out_len = val.size();
        return true;
    };
    cb.call_native_static =
        [](void *user_data, const char *class_name, size_t class_len, const char *fn_name,
           size_t fn_len, std::span<const PreparedGuest::NativeArg> args,
           PreparedGuest::ScalarKind ret_kind, std::uint32_t *out_raw_bits) -> bool {
        auto *st = static_cast<MockState *>(user_data);
        const std::string_view cls(class_name, class_len);
        const std::string_view fn(fn_name, fn_len);
        if (cls == "Debug" && fn == "Trace" && args.size() == 2 &&
            args[0].kind == PreparedGuest::NativeArg::Kind::String &&
            ret_kind == PreparedGuest::ScalarKind::None) {
            st->combined.assign(args[0].str_ptr, args[0].str_len);
            *out_raw_bits = 0;
            return true;
        }
        if (cls == "Utility" && fn == "SetINIFloat" && args.size() == 2 &&
            args[0].kind == PreparedGuest::NativeArg::Kind::String &&
            ret_kind == PreparedGuest::ScalarKind::None) {
            st->ini_key.assign(args[0].str_ptr, args[0].str_len);
            *out_raw_bits = 0;
            return true;
        }
        return false;
    };

    BitWriter bw;
    // PROPGET loc(1) = self.HUD_MENU
    bw.write_opcode(28);
    bw.write_string("HUD_MENU");
    bw.write_member(3, 0);
    bw.write_local(2, 1);

    // STRCAT loc(1) = loc(1) + ":ok"
    bw.write_opcode(27);
    bw.write_local(2, 1);
    bw.write_local(2, 1);
    bw.write_string(":ok");

    // CALLSTATIC Debug.Trace(loc(1), 0) -> none
    bw.write_opcode(25);
    bw.write_bits(9, 2);
    bw.write_string("Debug");
    bw.write_string("Trace");
    bw.write_none();
    bw.write_local(2, 1);
    bw.write_int(0);

    // CALLSTATIC Utility.SetINIFloat(mem(2), 1.0) -> none
    bw.write_opcode(25);
    bw.write_bits(9, 2);
    bw.write_string("Utility");
    bw.write_string("SetINIFloat");
    bw.write_none();
    bw.write_member(3, 2);
    bw.write_float(1.0f);

    // RETURN loc(0)
    bw.write_opcode(26);
    bw.write_local(2, 0);

    constexpr std::uint64_t kTypeString = 2;
    const std::array<std::uint64_t, 3> types{kTypeInt, kTypeString, kTypeString};
    const std::array<std::uint64_t, 1> mem_types{kTypeString};
    std::string reason;
    const auto wasm = TranslatePackedFunction(
        {bw.position(), 10, 2, 3, bw.data(), 1, types, kTypeInt, "WidgetScript", mem_types},
        &reason);
    if (!Check(wasm.has_value(),
               ("String PROPGET + mem(k) string arg should translate: " + reason).c_str())) {
        return false;
    }

    const PreparedGuest guest(*wasm);
    const PreparedGuest::ScalarValue arg{PreparedGuest::ScalarKind::Int, 11};
    const auto res = guest.invokeScalarTimed({&arg, 1}, PreparedGuest::ScalarKind::Int, &cb);
    return Check(state.combined == "HUD Menu:ok" && state.ini_key == "fMyIni" &&
                     static_cast<std::int32_t>(res.value.raw_bits) == 11,
                 "String PROPGET + mem(k) string arg execution mismatch");
}

bool TestArraysAndMemberStringStrCat() {
    struct MockState {
        std::vector<std::int32_t> int_arr;
        std::vector<std::string> mem_str_arr{"a", "b"};
        std::string traced;
    } state;

    PreparedGuest::HostCallbacks cb{};
    cb.user_data = &state;
    cb.read_member_str = [](void *, std::uint32_t member_index, char *out_buf, size_t out_cap,
                            size_t *out_len) -> bool {
        if (member_index != 2 || out_cap < 8) {
            return false;
        }
        const std::string_view val = "root:";
        std::memcpy(out_buf, val.data(), val.size());
        *out_len = val.size();
        return true;
    };
    cb.array_create = [](void *user_data, std::uint32_t elem_raw_type, std::int32_t length,
                         std::int32_t *out_handle) -> bool {
        auto *st = static_cast<MockState *>(user_data);
        if (elem_raw_type != 3 || length < 0) {
            return false;
        }
        st->int_arr.assign(static_cast<std::size_t>(length), 0);
        *out_handle = 1;
        return true;
    };
    cb.array_length = [](void *user_data, std::int32_t handle, std::int32_t *out_len) -> bool {
        auto *st = static_cast<MockState *>(user_data);
        if (handle == 1) {
            *out_len = static_cast<std::int32_t>(st->int_arr.size());
            return true;
        }
        if (handle == -3) {
            *out_len = static_cast<std::int32_t>(st->mem_str_arr.size());
            return true;
        }
        return false;
    };
    cb.array_set = [](void *user_data, std::int32_t handle, std::int32_t index,
                      PreparedGuest::ScalarKind elem_kind, std::uint32_t raw_bits) -> bool {
        auto *st = static_cast<MockState *>(user_data);
        if (handle != 1 || elem_kind != PreparedGuest::ScalarKind::Int || index < 0 ||
            static_cast<std::size_t>(index) >= st->int_arr.size()) {
            return false;
        }
        st->int_arr[static_cast<std::size_t>(index)] = static_cast<std::int32_t>(raw_bits);
        return true;
    };
    cb.array_get = [](void *user_data, std::int32_t handle, std::int32_t index,
                      PreparedGuest::ScalarKind elem_kind, std::uint32_t *out_bits) -> bool {
        auto *st = static_cast<MockState *>(user_data);
        if (handle != 1 || elem_kind != PreparedGuest::ScalarKind::Int || index < 0 ||
            static_cast<std::size_t>(index) >= st->int_arr.size()) {
            return false;
        }
        *out_bits = static_cast<std::uint32_t>(st->int_arr[static_cast<std::size_t>(index)]);
        return true;
    };
    cb.array_get_str = [](void *user_data, std::int32_t handle, std::int32_t index, char *out_buf,
                          size_t out_cap, size_t *out_len) -> bool {
        auto *st = static_cast<MockState *>(user_data);
        if (handle != -3 || index < 0 ||
            static_cast<std::size_t>(index) >= st->mem_str_arr.size()) {
            return false;
        }
        const auto &s = st->mem_str_arr[static_cast<std::size_t>(index)];
        if (s.size() > out_cap) {
            return false;
        }
        std::memcpy(out_buf, s.data(), s.size());
        *out_len = s.size();
        return true;
    };
    cb.array_set_str = [](void *user_data, std::int32_t handle, std::int32_t index,
                          const char *str_ptr, size_t str_len) -> bool {
        auto *st = static_cast<MockState *>(user_data);
        if (handle != -3 || index < 0 ||
            static_cast<std::size_t>(index) >= st->mem_str_arr.size()) {
            return false;
        }
        st->mem_str_arr[static_cast<std::size_t>(index)].assign(str_ptr, str_len);
        return true;
    };
    cb.call_native_static =
        [](void *user_data, const char *class_name, size_t class_len, const char *fn_name,
           size_t fn_len, std::span<const PreparedGuest::NativeArg> args,
           PreparedGuest::ScalarKind ret_kind, std::uint32_t *out_raw_bits) -> bool {
        auto *st = static_cast<MockState *>(user_data);
        if (std::string_view(class_name, class_len) == "Debug" &&
            std::string_view(fn_name, fn_len) == "Trace" && args.size() == 2 &&
            args[0].kind == PreparedGuest::NativeArg::Kind::String &&
            ret_kind == PreparedGuest::ScalarKind::None) {
            st->traced.assign(args[0].str_ptr, args[0].str_len);
            *out_raw_bits = 0;
            return true;
        }
        return false;
    };

#ifdef SKYRIM_RUST_COMPILER
    {
        auto callbacks = cb;
        callbacks.array_find = [](void *user, std::int32_t handle, PreparedGuest::ScalarKind kind,
                                  std::uint32_t bits, std::int32_t start, bool reverse,
                                  std::int32_t *out) -> bool {
            const auto &values = static_cast<MockState *>(user)->int_arr;
            if (handle != 1 || kind != PreparedGuest::ScalarKind::Int || values.size() != 3 ||
                bits != 25 || start != (reverse ? -1 : 0)) {
                return false;
            }
            *out = reverse ? 2 : 0;
            return true;
        };

        BitWriter array;
        array.write_opcode(30);
        array.write_local(2, 0);
        array.write_int(3);
        array.write_opcode(31);
        array.write_local(2, 1);
        array.write_local(2, 0);
        for (const int index : {0, 2}) {
            array.write_opcode(33);
            array.write_local(2, 0);
            array.write_int(index);
            array.write_int(25);
        }
        array.write_opcode(32);
        array.write_local(2, 2);
        array.write_local(2, 0);
        array.write_int(2);
        for (const bool reverse : {false, true}) {
            array.write_opcode(reverse ? 35 : 34);
            array.write_local(2, 0);
            array.write_local(2, 3);
            array.write_local(2, 2);
            array.write_int(reverse ? -1 : 0);
            // Accumulate the length and both search results.
            array.write_opcode(1);
            array.write_local(2, 1);
            array.write_local(2, 1);
            array.write_local(2, 3);
        }
        array.write_opcode(26);
        array.write_local(2, 1);

        const std::array<std::uint64_t, 4> slots{13, kTypeInt, kTypeInt, kTypeInt};
        const PackedFunctionView view{array.position(), 8, 2, 0, array.data(), 0, slots};
        const auto rust = skyrim_wasm::runtime::TranslateRustScalar(view);
        const auto reference = TranslatePackedFunction(view);
        if (!Check(rust && reference, "Primitive array operations should translate")) {
            return false;
        }
        MockState isolated;
        callbacks.user_data = &isolated;
        for (const auto *bytes : {&*rust, &*reference}) {
            isolated.int_arr.clear();
            const PreparedGuest guest(*bytes);
            const auto result =
                guest.invokeScalarTimed({}, PreparedGuest::ScalarKind::Int, &callbacks);
            if (!Check(result.value.raw_bits == 5 &&
                           isolated.int_arr == std::vector<std::int32_t>{25, 0, 25},
                       "Array length, writes or search mismatch")) {
                return false;
            }
        }
    }
#endif

    BitWriter bw;
    // ARRAY_CREATE loc(1) = new Int[3]
    bw.write_opcode(30);
    bw.write_local(3, 1);
    bw.write_int(3);

    // ARRAY_SET_ELEMENT loc(1)[1] = 25
    bw.write_opcode(33);
    bw.write_local(3, 1);
    bw.write_int(1);
    bw.write_int(25);

    // ARRAY_GET_ELEMENT loc(4) = loc(1)[1]
    bw.write_opcode(32);
    bw.write_local(3, 4);
    bw.write_local(3, 1);
    bw.write_int(1);

    // ARRAY_LENGTH loc(5) = mem(3).Length
    bw.write_opcode(31);
    bw.write_local(3, 5);
    bw.write_member(3, 3);

    // ARRAY_GET_ELEMENT loc(6) = mem(3)[1]
    bw.write_opcode(32);
    bw.write_local(3, 6);
    bw.write_member(3, 3);
    bw.write_int(1);

    // STRCAT loc(6) = mem(2) + loc(6)
    bw.write_opcode(27);
    bw.write_local(3, 6);
    bw.write_member(3, 2);
    bw.write_local(3, 6);

    // ARRAY_SET_ELEMENT mem(3)[0] = loc(6)
    bw.write_opcode(33);
    bw.write_member(3, 3);
    bw.write_int(0);
    bw.write_local(3, 6);

    // CALLSTATIC Debug.Trace(loc(6), 0)
    bw.write_opcode(25);
    bw.write_bits(9, 2);
    bw.write_string("Debug");
    bw.write_string("Trace");
    bw.write_none();
    bw.write_local(3, 6);
    bw.write_int(0);

    // IADD loc(4) = loc(4) + loc(5)
    bw.write_opcode(1);
    bw.write_local(3, 4);
    bw.write_local(3, 4);
    bw.write_local(3, 5);

    // RETURN loc(4)
    bw.write_opcode(26);
    bw.write_local(3, 4);

    constexpr std::uint64_t kTypeString = 2;
    constexpr std::uint64_t kTypeStringArray = 12;
    constexpr std::uint64_t kTypeIntArray = 13;
    const std::array<std::uint64_t, 7> types{kTypeInt, kTypeIntArray, kTypeString, kTypeStringArray,
                                             kTypeInt, kTypeInt,      kTypeString};
    const std::array<std::uint64_t, 2> mem_types{kTypeString, kTypeStringArray};
    std::string reason;
    const auto wasm = TranslatePackedFunction(
        {bw.position(), 10, 3, 3, bw.data(), 1, types, kTypeInt, "WidgetScript", mem_types},
        &reason);
    if (!Check(wasm.has_value(),
               ("Arrays + mem(k) string STRCAT should translate: " + reason).c_str())) {
        return false;
    }

    const PreparedGuest guest(*wasm);
    const PreparedGuest::ScalarValue arg{PreparedGuest::ScalarKind::Int, 1};
    const auto res = guest.invokeScalarTimed({&arg, 1}, PreparedGuest::ScalarKind::Int, &cb);
    return Check(state.traced == "root:b" && state.mem_str_arr[0] == "root:b" &&
                     static_cast<std::int32_t>(res.value.raw_bits) == 27,
                 "Arrays + mem(k) string STRCAT execution mismatch");
}

bool TestStringParamsAndReturn() {
    // Function String Greet(String name) -> "hi:" + name
    BitWriter bw;
    bw.write_opcode(27); // STRCAT local1, "hi:", local0
    bw.write_local(1, 1);
    bw.write_string("hi:");
    bw.write_local(1, 0);
    bw.write_opcode(26); // RETURN local1
    bw.write_local(1, 1);

    const std::array<std::uint64_t, 2> types{kTypeString, kTypeString};
    std::string reason;
    const auto wasm = TranslatePackedFunction(
        {bw.position(), 8, 1, 0, bw.data(), 1, types, kTypeString}, &reason);
    if (!Check(wasm.has_value(), ("String param/return should translate: " + reason).c_str())) {
        return false;
    }
    const PreparedGuest guest(*wasm);
    PreparedGuest::ScalarValue arg{};
    arg.kind = PreparedGuest::ScalarKind::String;
    arg.str_value = "Dovahkiin";
    const auto res = guest.invokeScalarTimed({&arg, 1}, PreparedGuest::ScalarKind::String);
#ifdef SKYRIM_RUST_COMPILER
    BitWriter setter;
    setter.write_opcode(27);
    setter.write_local(1, 1);
    setter.write_string("hi:");
    setter.write_local(1, 0);
    setter.write_opcode(29);
    setter.write_string("Label");
    setter.write_member(2, 0);
    setter.write_local(1, 1);
    setter.write_opcode(26);
    setter.write_local(1, 1);
    const PackedFunctionView view{setter.position(), 8, 1, 2, setter.data(), 1, types, kTypeString};
    const auto rust = skyrim_wasm::runtime::TranslateRustScalar(view);
    const auto reference = TranslatePackedFunction(view);
    if (!Check(rust && reference, "String property setter should translate")) {
        return false;
    }

    for (const auto *bytes : {&*rust, &*reference}) {
        std::vector<std::string> writes;
        PreparedGuest::HostCallbacks callbacks{};
        callbacks.user_data = &writes;
        callbacks.prop_set = [](void *user, std::int32_t receiver, const char *name,
                                std::size_t length, PreparedGuest::ScalarKind kind, std::uint32_t,
                                const char *value, std::size_t size) -> bool {
            if (receiver != -1 || std::string_view(name, length) != "Label" ||
                kind != PreparedGuest::ScalarKind::String || !value) {
                return false;
            }
            static_cast<std::vector<std::string> *>(user)->emplace_back(value, size);
            return true;
        };
        const PreparedGuest compiled(*bytes);
        const auto result =
            compiled.invokeScalarTimed({&arg, 1}, PreparedGuest::ScalarKind::String, &callbacks);
        if (!Check(result.value.str_value == res.value.str_value && writes.size() == 1 &&
                       writes.front() == res.value.str_value,
                   "String property setter mismatch")) {
            return false;
        }
    }
#endif
    return Check(res.value.str_value == "hi:Dovahkiin", "String param/return mismatch");
}

bool TestObjectHandlesCastPropSetAndArrayFind() {
    // Function Int Check(Object obj):
    //   if obj == None -> PropSet(self, "Flag", 0); return -1
    //   Cast obj -> String s; PropSet(obj, "Label", s)
    //   Int[] arr = new Int[3]; arr[0]=10; arr[1]=20; arr[2]=10
    //   return arr.RFind(10, -1)  -> 2
    struct ObjState {
        std::int32_t prop_handle{0};
        std::string prop_name;
        std::string prop_str;
        std::vector<std::int32_t> arr;
    } state{};

    PreparedGuest::HostCallbacks cb{};
    cb.user_data = &state;
    cb.obj_to_str = [](void *, std::int32_t h, char *buf, std::size_t cap,
                       std::size_t *len) -> bool {
        const std::string s = "Obj#" + std::to_string(h);
        if (s.size() > cap) {
            return false;
        }
        std::memcpy(buf, s.data(), s.size());
        *len = s.size();
        return true;
    };
    cb.prop_set = [](void *ud, std::int32_t obj_h, const char *p, std::size_t plen,
                     PreparedGuest::ScalarKind kind, std::uint32_t, const char *sp,
                     std::size_t slen) -> bool {
        auto *st = static_cast<ObjState *>(ud);
        st->prop_handle = obj_h;
        st->prop_name.assign(p, plen);
        if (kind == PreparedGuest::ScalarKind::String && sp != nullptr) {
            st->prop_str.assign(sp, slen);
        }
        return true;
    };
    cb.array_create = [](void *ud, std::uint32_t, std::int32_t len, std::int32_t *out) -> bool {
        static_cast<ObjState *>(ud)->arr.assign(static_cast<std::size_t>(len), 0);
        *out = 1;
        return true;
    };
    cb.array_set = [](void *ud, std::int32_t, std::int32_t idx, PreparedGuest::ScalarKind,
                      std::uint32_t bits) -> bool {
        static_cast<ObjState *>(ud)->arr[static_cast<std::size_t>(idx)] =
            static_cast<std::int32_t>(bits);
        return true;
    };
    cb.array_find = [](void *ud, std::int32_t, PreparedGuest::ScalarKind, std::uint32_t bits,
                       std::int32_t start, bool reverse, std::int32_t *out) -> bool {
        const auto &a = static_cast<ObjState *>(ud)->arr;
        const auto target = static_cast<std::int32_t>(bits);
        const auto len = static_cast<std::int32_t>(a.size());
        std::int32_t i = (start < 0) ? (reverse ? len - 1 : 0) : start;
        const std::int32_t step = reverse ? -1 : 1;
        *out = -1;
        for (; i >= 0 && i < len; i += step) {
            if (a[static_cast<std::size_t>(i)] == target) {
                *out = i;
                return true;
            }
        }
        return true;
    };

    BitWriter bw;
    // 0: CMP_EQ local1(Bool), local0(Object), none
    bw.write_opcode(15);
    bw.write_local(3, 1);
    bw.write_local(3, 0);
    bw.write_none();
    // 1: JMPF local1 -> 3
    bw.write_opcode(22);
    bw.write_local(3, 1);
    const std::uint32_t jmp_non_null = bw.position();
    bw.write_bits(8, 0);
    // 2: RETURN -1
    bw.write_opcode(26);
    bw.write_int(-1);
    bw.patch_bits(jmp_non_null, 8, bw.position());
    // 3: CAST local2(String), local0(Object)
    bw.write_opcode(14);
    bw.write_local(3, 2);
    bw.write_local(3, 0);
    // 4: PROPSET "Label", local0(Object), local2(String)
    bw.write_opcode(29);
    bw.write_string("Label");
    bw.write_local(3, 0);
    bw.write_local(3, 2);
    // 5: ARRAY_CREATE local3(Int[]), 3
    bw.write_opcode(30);
    bw.write_local(3, 3);
    bw.write_int(3);
    // 6: ARRAY_SETELEMENT local3, 0, 10
    bw.write_opcode(33);
    bw.write_local(3, 3);
    bw.write_int(0);
    bw.write_int(10);
    // 7: ARRAY_SETELEMENT local3, 1, 20
    bw.write_opcode(33);
    bw.write_local(3, 3);
    bw.write_int(1);
    bw.write_int(20);
    // 8: ARRAY_SETELEMENT local3, 2, 10
    bw.write_opcode(33);
    bw.write_local(3, 3);
    bw.write_int(2);
    bw.write_int(10);
    // 9: ARRAY_RFINDELEMENT local3, local4(Int), 10, -1
    bw.write_opcode(35);
    bw.write_local(3, 3);
    bw.write_local(3, 4);
    bw.write_int(10);
    bw.write_int(-1);
    // 10: RETURN local4
    bw.write_opcode(26);
    bw.write_local(3, 4);

    const std::array<std::uint64_t, 5> types{1ULL, kTypeBool, kTypeString, 13ULL, kTypeInt};
    std::string reason;
    const auto wasm =
        TranslatePackedFunction({bw.position(), 8, 3, 0, bw.data(), 1, types, kTypeInt}, &reason);
    if (!Check(wasm.has_value(),
               ("Object + Cast + PropSet + RFind should translate: " + reason).c_str())) {
        return false;
    }

    const PreparedGuest guest(*wasm);
    const PreparedGuest::ScalarValue none_arg{PreparedGuest::ScalarKind::Object, 0};
    const auto r0 = guest.invokeScalarTimed({&none_arg, 1}, PreparedGuest::ScalarKind::Int, &cb);
    if (!Check(static_cast<std::int32_t>(r0.value.raw_bits) == -1,
               "Object == None branch mismatch")) {
        return false;
    }
    const PreparedGuest::ScalarValue obj_arg{PreparedGuest::ScalarKind::Object, 7};
    const auto r1 = guest.invokeScalarTimed({&obj_arg, 1}, PreparedGuest::ScalarKind::Int, &cb);
    return Check(static_cast<std::int32_t>(r1.value.raw_bits) == 2 && state.prop_handle == 7 &&
                     state.prop_name == "Label" && state.prop_str == "Obj#7",
                 "Object + Cast + PropSet + RFind execution mismatch");
}

bool TestUnstructuredCfgRelooper() {
    // Do-while loop using a backward JMPT + early break out of loop:
    //   acc = 0; i = 0;
    //   loop:
    //     acc += i; i += 1;
    //     if (acc >= 6) goto done;  // forward jump out of loop (unstructured)
    //     if (i < n) goto loop;     // backward JMPT
    //   done: return acc;
    BitWriter bw;
    // 0: ASSIGN acc(local1), 0
    bw.write_opcode(13);
    bw.write_local(2, 1);
    bw.write_int(0);
    // 1: ASSIGN i(local2), 0
    bw.write_opcode(13);
    bw.write_local(2, 2);
    bw.write_int(0);

    const std::uint32_t loop_bit = bw.position();
    // 2: IADD acc, acc, i
    bw.write_opcode(1);
    bw.write_local(2, 1);
    bw.write_local(2, 1);
    bw.write_local(2, 2);
    // 3: IADD i, i, 1
    bw.write_opcode(1);
    bw.write_local(2, 2);
    bw.write_local(2, 2);
    bw.write_int(1);
    // 4: CMP_GTE cond(local3), acc, 6
    bw.write_opcode(19);
    bw.write_local(2, 3);
    bw.write_local(2, 1);
    bw.write_int(6);
    // 5: JMPT cond, done (early break!)
    bw.write_opcode(21);
    bw.write_local(2, 3);
    const std::uint32_t break_patch = bw.position();
    bw.write_bits(8, 0);
    // 6: CMP_LT cond(local3), i, n(local0)
    bw.write_opcode(16);
    bw.write_local(2, 3);
    bw.write_local(2, 2);
    bw.write_local(2, 0);
    // 7: JMPT cond, loop (backward conditional jump!)
    bw.write_opcode(21);
    bw.write_local(2, 3);
    bw.write_bits(8, loop_bit);

    const std::uint32_t done_bit = bw.position();
    bw.patch_bits(break_patch, 8, done_bit);
    // 8: RETURN acc
    bw.write_opcode(26);
    bw.write_local(2, 1);

    const std::array<std::uint64_t, 4> types{kTypeInt, kTypeInt, kTypeInt, kTypeBool};
    std::string reason;
    const auto wasm =
        TranslatePackedFunction({bw.position(), 8, 2, 0, bw.data(), 1, types, kTypeInt}, &reason);
    if (!Check(wasm.has_value(), ("Unstructured CFG should translate: " + reason).c_str())) {
        return false;
    }

    const PreparedGuest guest(*wasm);
    // n=3 -> 0+1+2 = 3 (<6)
    const PreparedGuest::ScalarValue arg3{PreparedGuest::ScalarKind::Int, 3};
    const auto r3 = guest.invokeScalarTimed({&arg3, 1}, PreparedGuest::ScalarKind::Int);
    if (!Check(static_cast<std::int32_t>(r3.value.raw_bits) == 3,
               "Unstructured CFG n=3 mismatch")) {
        return false;
    }
    // n=10 -> 0+1+2+3 = 6 (>=6, breaks early!)
    const PreparedGuest::ScalarValue arg10{PreparedGuest::ScalarKind::Int, 10};
    const auto r10 = guest.invokeScalarTimed({&arg10, 1}, PreparedGuest::ScalarKind::Int);
    return Check(static_cast<std::int32_t>(r10.value.raw_bits) == 6,
                 "Unstructured CFG n=10 early-break mismatch");
}

#ifdef SKYRIM_RUST_COMPILER
bool TestStateAndMemberDispatch() {
    BitWriter bw;
    bw.write_opcode(23);
    bw.write_bits(9, 1);
    bw.write_string("GoToState");
    bw.write_member(2, 0);
    bw.write_none();
    bw.write_string("Running");
    bw.write_opcode(23);
    bw.write_bits(9, 1);
    bw.write_string("CountActors");
    bw.write_local(1, 0);
    bw.write_local(1, 1);
    bw.write_member(2, 2);
    bw.write_opcode(26);
    bw.write_local(1, 1);
    const std::array<std::uint64_t, 2> slots{1, kTypeInt};
    const std::array<std::uint64_t, 1> members{11};
    const PackedFunctionView view{bw.position(), 8,        1,       2,      bw.data(), 1,
                                  slots,         kTypeInt, "Probe", members};
    const auto suspend = [](void *, const skyrim_wasm::runtime::NativeCallQuery &) {
        return false;
    };
    const auto rust = skyrim_wasm::runtime::TranslateRustResumable(view, suspend);
    const auto reference = skyrim_wasm::runtime::TranslateResumableFunction(view, nullptr, suspend);
    if (!Check(rust && reference, "State and member dispatch should translate")) {
        return false;
    }
    PreparedGuest::HostCallbacks callbacks{};
    callbacks.suspend_call = [](void *user, bool is_static, std::int32_t rk, std::uint32_t handle,
                                const char *, std::size_t, const char *name, std::size_t length,
                                std::span<const PreparedGuest::NativeArg> args,
                                PreparedGuest::ScalarKind kind, std::int32_t dst) {
        auto &state = *static_cast<std::string *>(user);
        if (is_static || args.size() != 1) {
            return false;
        }
        if (std::string_view(name, length) == "GoToState" && state.empty() && rk == 0 &&
            dst == -1 && kind == PreparedGuest::ScalarKind::None &&
            args[0].kind == PreparedGuest::NativeArg::Kind::String) {
            state.assign(args[0].str_ptr, args[0].str_len);
            return true;
        }
        return state == "Running" && rk == 3 && handle == 17 && dst == 1 &&
               std::string_view(name, length) == "CountActors" &&
               kind == PreparedGuest::ScalarKind::Int &&
               args[0].kind == PreparedGuest::NativeArg::Kind::Array &&
               static_cast<std::int32_t>(args[0].raw_bits) == -2;
    };
    for (const auto *plan : {&*rust, &*reference}) {
        std::string state;
        callbacks.user_data = &state;
        const PreparedGuest guest(plan->wasm);
        std::vector<std::uint8_t> snapshot;
        const PreparedGuest::ScalarValue actor{PreparedGuest::ScalarKind::Object, 17};
        const PreparedGuest::ScalarValue count{PreparedGuest::ScalarKind::Int, 3};
        PreparedGuest::ScalarValue out{};
        const auto result = PreparedGuest::ScalarKind::Int;
        if (!Check(guest.invokeResumableStep(snapshot, plan->state_ptr, {&actor, 1}, -1, nullptr,
                                             result, out, &callbacks) == 1 &&
                       state == "Running" &&
                       guest.invokeResumableStep(snapshot, plan->state_ptr, {}, -1, nullptr, result,
                                                 out, &callbacks) == 1 &&
                       guest.invokeResumableStep(snapshot, plan->state_ptr, {}, 1, &count, result,
                                                 out, &callbacks) == 0 &&
                       out.raw_bits == 3,
                   "State transition or object dispatch mismatch")) {
            return false;
        }
    }
    return true;
}

bool TestMixedCallEligibility() {
    // Helper.Read() + Parent.Read() across a single Utility.Wait.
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
    const auto rust = skyrim_wasm::runtime::TranslateRustResumable(view, filter, &events);
    const auto reference =
        skyrim_wasm::runtime::TranslateResumableFunction(view, nullptr, filter, &events);
    if (!Check(rust && reference, "Mixed calls should translate")) {
        return false;
    }

    PreparedGuest::HostCallbacks callbacks{};
    callbacks.user_data = &events;
    callbacks.call_native_static = [](void *user, const char *cls, size_t size, const char *name,
                                      size_t length, std::span<const PreparedGuest::NativeArg>,
                                      PreparedGuest::ScalarKind kind, std::uint32_t *result) {
        static_cast<std::string *>(user)->append("static");
        *result = 35;
        return std::string_view(cls, size) == "Helper" &&
               std::string_view(name, length) == "Read" && kind == PreparedGuest::ScalarKind::Int;
    };
    callbacks.suspend_call = [](void *user, bool is_static, std::int32_t, std::uint32_t,
                                const char *cls, std::size_t size, const char *name,
                                std::size_t length, std::span<const PreparedGuest::NativeArg> args,
                                PreparedGuest::ScalarKind kind, std::int32_t dst) {
        static_cast<std::string *>(user)->append("/wait");
        return is_static && std::string_view(cls, size) == "Utility" &&
               std::string_view(name, length) == "Wait" &&
               kind == PreparedGuest::ScalarKind::None && dst == -1 && args.size() == 1 &&
               args[0].raw_bits == 0x3f000000;
    };
    callbacks.call_native_method = [](void *user, std::int32_t receiver, std::uint32_t,
                                      const char *name, size_t length,
                                      std::span<const PreparedGuest::NativeArg>,
                                      PreparedGuest::ScalarKind kind, std::uint32_t *result) {
        static_cast<std::string *>(user)->append("/parent");
        *result = 7;
        return receiver == 2 && std::string_view(name, length) == "Read" &&
               kind == PreparedGuest::ScalarKind::Int;
    };

    for (const auto *plan : {&*rust, &*reference}) {
        events.clear();
        const PreparedGuest guest(plan->wasm);
        PreparedGuest::ScalarValue result{};
        std::vector<std::uint8_t> snapshot;
        const auto step = [&]() {
            return guest.invokeResumableStep(snapshot, plan->state_ptr, {}, -1, nullptr,
                                             PreparedGuest::ScalarKind::Int, result, &callbacks);
        };
        if (!Check(step() == 1 && events == "static/wait", "Unexpected mixed suspension order")) {
            return false;
        }
        if (!Check(step() == 0 && result.raw_bits == 42 && events == "static/wait/parent",
                   "Mixed resume replayed or skipped a call")) {
            return false;
        }
    }
    return true;
}
#endif

bool TestResumableSuspendAndResume() {
    // Function Int SumSuspended(Int n):
    //   acc = 0; i = 0
    //   while (i < n):
    //     tmp = Helper.Compute(i)  // suspending call!
    //     acc = acc + tmp
    //     i = i + 1
    //   return acc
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
                         std::span<const PreparedGuest::NativeArg> args, PreparedGuest::ScalarKind,
                         std::int32_t dst_local) -> bool {
        auto *s = static_cast<SuspendState *>(ud);
        s->active = true;
        s->fn_name.assign(fn_ptr, fn_len);
        s->arg0 = args.empty() ? 0 : static_cast<std::int32_t>(args[0].raw_bits);
        s->dst_local = dst_local;
        return true;
    };

    BitWriter bw;
    // 0: ASSIGN acc(1), 0
    bw.write_opcode(13);
    bw.write_local(3, 1);
    bw.write_int(0);
    // 1: ASSIGN i(2), 0
    bw.write_opcode(13);
    bw.write_local(3, 2);
    bw.write_int(0);

    const std::uint32_t loop_bit = bw.position();
    // 2: CMP_LT cond(3), i(2), n(0)
    bw.write_opcode(16);
    bw.write_local(3, 3);
    bw.write_local(3, 2);
    bw.write_local(3, 0);
    // 3: JMPF cond(3) -> done
    bw.write_opcode(22);
    bw.write_local(3, 3);
    const std::uint32_t exit_patch = bw.position();
    bw.write_bits(10, 0);
    // 4: CALLSTATIC "Helper", "Compute", tmp(4), argc=1, i(2)
    bw.write_opcode(25);
    bw.write_bits(9, 1);
    bw.write_string("Helper");
    bw.write_string("Compute");
    bw.write_local(3, 4);
    bw.write_local(3, 2);
    // 5: IADD acc(1), acc(1), tmp(4)
    bw.write_opcode(1);
    bw.write_local(3, 1);
    bw.write_local(3, 1);
    bw.write_local(3, 4);
    // 6: IADD i(2), i(2), 1
    bw.write_opcode(1);
    bw.write_local(3, 2);
    bw.write_local(3, 2);
    bw.write_int(1);
    // 7: JMP loop_bit
    bw.write_opcode(20);
    bw.write_bits(10, loop_bit);

    bw.patch_bits(exit_patch, 10, bw.position());
    // 8: RETURN acc(1)
    bw.write_opcode(26);
    bw.write_local(3, 1);

    const std::array<std::uint64_t, 5> types{kTypeInt, kTypeInt, kTypeInt, kTypeBool, kTypeInt};
    std::string reason;
    const auto reject_sync = [](void *, const skyrim_wasm::runtime::NativeCallQuery &) {
        return false;
    };
    const auto plan = skyrim_wasm::runtime::TranslateResumableFunction(
        {bw.position(), 10, 3, 0, bw.data(), 1, types, kTypeInt}, &reason, reject_sync);
    if (!Check(plan.has_value(), ("Resumable function should translate: " + reason).c_str())) {
        return false;
    }

    const auto verify = [&](const skyrim_wasm::runtime::ResumablePlan &compiled) {
        st = {};
        const PreparedGuest guest(compiled.wasm);
        std::vector<std::uint8_t> mem;
        const PreparedGuest::ScalarValue init_arg{PreparedGuest::ScalarKind::Int, 2};
        PreparedGuest::ScalarValue out_ret{};

        // Step 0 -> suspends on Helper.Compute(0)
        int32_t status =
            guest.invokeResumableStep(mem, compiled.state_ptr, {&init_arg, 1}, -1, nullptr,
                                      PreparedGuest::ScalarKind::Int, out_ret, &cb);
        if (!Check(status == 1 && st.dst_local == 4 && st.active && st.fn_name == "Compute" &&
                       st.arg0 == 0,
                   "Resumable step 0 should suspend on Compute(0)")) {
            return false;
        }

        // Resume with 10 -> suspends on Helper.Compute(1)
        st.active = false;
        const PreparedGuest::ScalarValue r0{PreparedGuest::ScalarKind::Int, 10};
        status = guest.invokeResumableStep(mem, compiled.state_ptr, {}, st.dst_local, &r0,
                                           PreparedGuest::ScalarKind::Int, out_ret, &cb);
        if (!Check(status == 1 && st.dst_local == 4 && st.active && st.fn_name == "Compute" &&
                       st.arg0 == 1,
                   "Resumable step 1 should suspend on Compute(1)")) {
            return false;
        }

        // Resume with 20 -> completes with 10 + 20 = 30
        st.active = false;
        const PreparedGuest::ScalarValue r1{PreparedGuest::ScalarKind::Int, 20};
        status = guest.invokeResumableStep(mem, compiled.state_ptr, {}, st.dst_local, &r1,
                                           PreparedGuest::ScalarKind::Int, out_ret, &cb);
        return Check(status == 0 && !st.active && static_cast<std::int32_t>(out_ret.raw_bits) == 30,
                     "Resumable completion value mismatch");
    };
    if (!verify(*plan)) {
        return false;
    }
#ifdef SKYRIM_RUST_COMPILER
    const auto rust = skyrim_wasm::runtime::TranslateRustResumable(
        {bw.position(), 10, 3, 0, bw.data(), 1, types, kTypeInt});
    if (!Check(rust && rust->local_count == plan->local_count &&
                   rust->var_raw_types == plan->var_raw_types,
               "Rust resumable plan metadata mismatch")) {
        return false;
    }
    return verify(*rust);
#else
    return true;
#endif
}

} // namespace

int main() {
    try {
#ifdef SKYRIM_RUST_COMPILER
        if (!TestStateAndMemberDispatch() || !TestMixedCallEligibility()) {
            return 1;
        }
#endif
        if (!TestAffine() || !TestSumLoop() || !TestNegateAndLargeInt() || !TestIntDivAndMod() ||
            !TestFloatArithmeticAndMultiArg() || !TestNotAndCmpEq() ||
            !TestForwardBranchesIfElseAndLoop() || !TestRejections() || !TestHostCallbacks() ||
            !TestLatentLowering() || !TestIntComparisonsWraparound() ||
            !TestCastNopAndEarlyReturn() || !TestVoidReturnAndUnusedLocals() ||
            !TestImplicitVoidReturnAndEndJump() || !TestSelfCallMethodRoutes() ||
            !TestScalarMembersAndPropGet() || !TestGenericNativeCallFallback() ||
            !TestStrCatMemberArgsAndCallParent() || !TestStringPropGetAndMemberStringArg() ||
            !TestArraysAndMemberStringStrCat() || !TestStringParamsAndReturn() ||
            !TestObjectHandlesCastPropSetAndArrayFind() || !TestUnstructuredCfgRelooper() ||
            !TestResumableSuspendAndResume()) {
            return 1;
        }
        std::puts("Translator checks passed.");
        return 0;
    } catch (const std::exception &err) {
        std::fprintf(stderr, "UNHANDLED EXCEPTION: %s\n", err.what());
        return 1;
    }
}
