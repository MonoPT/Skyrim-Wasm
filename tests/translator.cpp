#include "../src/runtime/guest_call.h"
#include "../src/runtime/pex_translator.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

namespace {

using skyrim_wasm::runtime::PackedFunctionView;
using skyrim_wasm::runtime::PreparedGuest;
using skyrim_wasm::runtime::TranslatePackedFunction;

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

    void write_opcode(std::uint8_t opcode) {
        write_bits(6, opcode);
    }

    void write_local(std::uint8_t local_bits, std::uint32_t index) {
        write_bits(3, 6);
        write_bits(local_bits, index);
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

    const std::uint64_t *data() const noexcept {
        return words_.data();
    }

  private:
    std::vector<std::uint64_t> words_;
    std::uint32_t bit_pos_{0};
};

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

    const std::array<std::uint64_t, 3> types{3, 3, 3};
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

    // Reserve placeholder for JMPF exit (will patch or compute exact bits: 6+3+2+10 = 21 bits)
    const std::uint32_t jmpf_pos = bw.position();
    const std::uint32_t exit_target =
        jmpf_pos + 21 + (6 + 3 * (3 + 2)) + (6 + 3 * (3 + 2)) + (6 + 10);
    // Actually let's measure with a two-pass or exact bit count:
    // IADD acc, acc, i: 6 + 5 + 5 + 5 = 21 bits
    // IADD i, i, 1: 6 + 5 + 5 + 9 = 25 bits
    // JMP loop_start: 6 + 10 = 16 bits
    const std::uint32_t exact_exit = jmpf_pos + (6 + 5 + 10) + 21 + 25 + 16;

    bw.write_opcode(22); // JMPF cond, exact_exit
    bw.write_local(2, 3);
    bw.write_bits(10, exact_exit);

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

    if (!Check(bw.position() == exact_exit, "Sum loop bit layout mismatch")) {
        return false;
    }

    bw.write_opcode(26); // RETURN acc
    bw.write_local(2, 1);

    const std::array<std::uint64_t, 4> types{3, 3, 3, 5}; // Bool (5) for ::temp0 condition
    PackedFunctionView view{bw.position(), 10, 2, 0, bw.data(), 1, types};
    const auto wasm = TranslatePackedFunction(view);
    if (!Check(wasm.has_value(), "Sum should translate")) {
        return false;
    }

    PreparedGuest guest(*wasm);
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

    const std::array<std::uint64_t, 2> types{3, 3};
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

bool TestRejections() {
    BitWriter bw;
    bw.write_opcode(7); // IDIV (unsupported)
    bw.write_local(1, 0);
    bw.write_local(1, 0);
    bw.write_int(2);
    bw.write_opcode(26);
    bw.write_local(1, 0);

    const std::array<std::uint64_t, 1> types{3};
    if (!Check(!TranslatePackedFunction({bw.position(), 8, 1, 0, bw.data(), 1, types}).has_value(),
               "IDIV should be rejected")) {
        return false;
    }

    BitWriter valid_ret;
    valid_ret.write_opcode(26);
    valid_ret.write_local(1, 0);
    const std::array<std::uint64_t, 2> bad_types{3, 4}; // float local
    if (!Check(!TranslatePackedFunction(
                    {valid_ret.position(), 8, 1, 0, valid_ret.data(), 1, bad_types})
                    .has_value(),
               "Non-int local should be rejected")) {
        return false;
    }

    if (!Check(!TranslatePackedFunction({valid_ret.position(), 8, 1, 0, valid_ret.data(), 2, types})
                    .has_value(),
               "param_count != 1 should be rejected")) {
        return false;
    }

    BitWriter bool_ret;
    bool_ret.write_opcode(16); // CMP_LT local1 (Bool), local0, 1
    bool_ret.write_local(1, 1);
    bool_ret.write_local(1, 0);
    bool_ret.write_int(1);
    bool_ret.write_opcode(26); // RETURN local1 (Bool) -> must be rejected
    bool_ret.write_local(1, 1);
    const std::array<std::uint64_t, 2> bool_types{3, 5};
    if (!Check(
            !TranslatePackedFunction({bool_ret.position(), 8, 1, 0, bool_ret.data(), 1, bool_types})
                 .has_value(),
            "Returning Bool local should be rejected")) {
        return false;
    }

    return true;
}

} // namespace

int main() {
    if (!TestAffine() || !TestSumLoop() || !TestNegateAndLargeInt() || !TestRejections()) {
        return 1;
    }
    std::puts("Translator checks passed.");
    return 0;
}
