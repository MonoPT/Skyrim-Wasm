#include "pex_translator.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

namespace skyrim_wasm::runtime {
namespace {

constexpr std::uint64_t kRawTypeInt = 3;
constexpr std::uint64_t kRawTypeBool = 5;

enum class Opcode : std::uint8_t {
    kNop = 0,
    kIadd = 1,
    kIsub = 3,
    kImul = 5,
    kIneg = 11,
    kAssign = 13,
    kCmpLt = 16,
    kCmpLte = 17,
    kCmpGt = 18,
    kCmpGte = 19,
    kJmp = 20,
    kJmpT = 21,
    kJmpF = 22,
    kReturn = 26,
};

enum class ArgKind : std::uint8_t {
    kNone = 0,
    kInt = 3,
    kLocal = 6,
};

struct Operand {
    ArgKind kind{ArgKind::kNone};
    std::int32_t int_value{0};
    std::uint32_t local_index{0};
};

struct Instruction {
    std::uint32_t bit_offset{0};
    Opcode opcode{Opcode::kNop};
    std::array<Operand, 3> operands{};
    std::uint32_t operand_count{0};
    std::uint32_t jump_bit_target{0};
    std::uint32_t jump_index{0};
};

class BitReader {
  public:
    BitReader(const std::uint64_t *words, std::uint32_t total_bits)
        : words_(words), total_bits_(total_bits) {
    }

    std::uint32_t position() const noexcept {
        return bit_pos_;
    }

    bool at_end() const noexcept {
        return bit_pos_ >= total_bits_;
    }

    bool read_bits(std::uint32_t count, std::uint64_t &out) noexcept {
        if (count == 0) {
            out = 0;
            return true;
        }
        if (count > 64 || bit_pos_ + count > total_bits_) {
            return false;
        }

        const std::uint32_t word_idx = bit_pos_ >> 6;
        const std::uint32_t bit_off = bit_pos_ & 63U;
        std::uint64_t value = words_[word_idx] >> bit_off;
        if (bit_off + count > 64) {
            value |= words_[word_idx + 1] << (64U - bit_off);
        }

        const std::uint64_t mask =
            (count == 64) ? ~std::uint64_t{0} : ((std::uint64_t{1} << count) - 1U);
        out = value & mask;
        bit_pos_ += count;
        return true;
    }

  private:
    const std::uint64_t *words_;
    std::uint32_t total_bits_;
    std::uint32_t bit_pos_{0};
};

bool ReadOperand(BitReader &reader, std::uint8_t local_bits, Operand &out) noexcept {
    std::uint64_t type_raw = 0;
    if (!reader.read_bits(3, type_raw)) {
        return false;
    }

    switch (type_raw) {
    case 3: { // kInt (variable-length: 6, 6+9, or 6+9+19 bits)
        std::uint64_t chunk1 = 0;
        if (!reader.read_bits(6, chunk1)) {
            return false;
        }
        std::uint32_t acc = static_cast<std::uint32_t>(chunk1 & 0x1FU);
        if ((chunk1 & 0x20U) == 0) {
            std::uint64_t chunk2 = 0;
            if (!reader.read_bits(9, chunk2)) {
                return false;
            }
            acc |= static_cast<std::uint32_t>((chunk2 & 0xFFU) << 5U);
            if ((chunk2 & 0x100U) == 0) {
                std::uint64_t chunk3 = 0;
                if (!reader.read_bits(19, chunk3)) {
                    return false;
                }
                acc |= static_cast<std::uint32_t>(chunk3 << 13U);
            }
        }
        // OpenPapyrus packs kInt literals with 32-bit ZigZag encoding.
        const std::uint32_t decoded = (acc >> 1U) ^ (~(acc & 1U) + 1U);
        out.kind = ArgKind::kInt;
        out.int_value = static_cast<std::int32_t>(decoded);
        return true;
    }
    case 6: { // kLocal
        std::uint64_t index = 0;
        if (local_bits > 32 || !reader.read_bits(local_bits, index)) {
            return false;
        }
        out.kind = ArgKind::kLocal;
        out.local_index = static_cast<std::uint32_t>(index);
        return true;
    }
    default:
        return false;
    }
}

bool DecodeInstructions(const PackedFunctionView &fn, std::vector<Instruction> &out,
                        std::string *reject_reason) {
    auto fail = [&](const char *msg) {
        if (reject_reason != nullptr) {
            *reject_reason = msg;
        }
        return false;
    };

    if (fn.instructions == nullptr || fn.num_instruction_bits == 0 ||
        fn.jump_target_bit_count > 32) {
        return fail("invalid stream header");
    }

    BitReader reader(fn.instructions, fn.num_instruction_bits);
    while (!reader.at_end()) {
        Instruction ins{};
        ins.bit_offset = reader.position();

        std::uint64_t op_raw = 0;
        if (!reader.read_bits(6, op_raw)) {
            return fail("truncated opcode");
        }

        const auto op = static_cast<Opcode>(op_raw);
        ins.opcode = op;

        switch (op) {
        case Opcode::kIadd:
        case Opcode::kIsub:
        case Opcode::kImul:
        case Opcode::kCmpLt:
        case Opcode::kCmpLte:
        case Opcode::kCmpGt:
        case Opcode::kCmpGte:
            ins.operand_count = 3;
            for (std::uint32_t i = 0; i < 3; ++i) {
                if (!ReadOperand(reader, fn.local_var_bit_count, ins.operands[i])) {
                    return fail("bad 3-arg operand");
                }
            }
            break;
        case Opcode::kIneg:
        case Opcode::kAssign:
            ins.operand_count = 2;
            for (std::uint32_t i = 0; i < 2; ++i) {
                if (!ReadOperand(reader, fn.local_var_bit_count, ins.operands[i])) {
                    return fail("bad 2-arg operand");
                }
            }
            break;
        case Opcode::kJmp: {
            std::uint64_t target = 0;
            if (!reader.read_bits(fn.jump_target_bit_count, target)) {
                return fail("truncated JMP target");
            }
            ins.jump_bit_target = static_cast<std::uint32_t>(target);
            break;
        }
        case Opcode::kJmpF: {
            ins.operand_count = 1;
            if (!ReadOperand(reader, fn.local_var_bit_count, ins.operands[0])) {
                return fail("bad JMPF operand");
            }
            std::uint64_t target = 0;
            if (!reader.read_bits(fn.jump_target_bit_count, target)) {
                return fail("truncated JMPF target");
            }
            ins.jump_bit_target = static_cast<std::uint32_t>(target);
            break;
        }
        case Opcode::kReturn:
            ins.operand_count = 1;
            if (!ReadOperand(reader, fn.local_var_bit_count, ins.operands[0])) {
                return fail("bad RETURN operand");
            }
            break;
        default: {
            char buf[64]{};
            std::snprintf(buf, sizeof(buf), "unsupported opcode %u at bit %u",
                          static_cast<unsigned>(op_raw), ins.bit_offset);
            return fail(buf);
        }
        }

        out.push_back(ins);
    }

    if (out.empty()) {
        return fail("empty stream");
    }

    for (std::size_t idx = 0; idx < out.size(); ++idx) {
        auto &ins = out[idx];
        if (ins.opcode != Opcode::kJmp && ins.opcode != Opcode::kJmpF) {
            continue;
        }
        bool matched = false;
        for (std::size_t j = 0; j < out.size(); ++j) {
            if (out[j].bit_offset == ins.jump_bit_target) {
                ins.jump_index = static_cast<std::uint32_t>(j);
                matched = true;
                break;
            }
        }
        if (!matched) {
            char buf[128]{};
            std::snprintf(buf, sizeof(buf),
                          "unmatched jump target=%u (jbits=%u) at idx=%zu bit=%u (count=%zu)",
                          ins.jump_bit_target, fn.jump_target_bit_count, idx, ins.bit_offset,
                          out.size());
            return fail(buf);
        }
    }

    return true;
}

void AppendUleb128(std::vector<std::uint8_t> &buf, std::uint32_t value) {
    do {
        std::uint8_t byte = static_cast<std::uint8_t>(value & 0x7FU);
        value >>= 7U;
        if (value != 0) {
            byte |= 0x80U;
        }
        buf.push_back(byte);
    } while (value != 0);
}

void AppendSleb128(std::vector<std::uint8_t> &buf, std::int32_t value) {
    bool more = true;
    while (more) {
        std::uint8_t byte = static_cast<std::uint8_t>(value & 0x7F);
        value >>= 7;
        const bool sign_bit = (byte & 0x40U) != 0;
        if ((value == 0 && !sign_bit) || (value == -1 && sign_bit)) {
            more = false;
        } else {
            byte |= 0x80U;
        }
        buf.push_back(byte);
    }
}

void AppendSection(std::vector<std::uint8_t> &wasm, std::uint8_t id,
                   const std::vector<std::uint8_t> &payload) {
    wasm.push_back(id);
    AppendUleb128(wasm, static_cast<std::uint32_t>(payload.size()));
    wasm.insert(wasm.end(), payload.begin(), payload.end());
}

void EmitRead(std::vector<std::uint8_t> &body, const Operand &op) {
    if (op.kind == ArgKind::kInt) {
        body.push_back(0x41); // i32.const
        AppendSleb128(body, op.int_value);
    } else {
        body.push_back(0x20); // local.get
        AppendUleb128(body, op.local_index);
    }
}

bool EmitInstruction(std::vector<std::uint8_t> &body, const Instruction &ins,
                     std::span<const std::uint64_t> var_raw_types, std::vector<bool> &initialized) {
    const auto local_count = static_cast<std::uint32_t>(var_raw_types.size());
    auto check_int_read = [&](const Operand &op) -> bool {
        if (op.kind == ArgKind::kInt) {
            return true;
        }
        return op.kind == ArgKind::kLocal && op.local_index < local_count &&
               var_raw_types[op.local_index] == kRawTypeInt && initialized[op.local_index];
    };
    auto check_int_write = [&](const Operand &op) -> bool {
        return op.kind == ArgKind::kLocal && op.local_index < local_count &&
               var_raw_types[op.local_index] == kRawTypeInt;
    };
    auto check_cmp_write = [&](const Operand &op) -> bool {
        return op.kind == ArgKind::kLocal && op.local_index < local_count &&
               (var_raw_types[op.local_index] == kRawTypeBool ||
                var_raw_types[op.local_index] == kRawTypeInt);
    };

    switch (ins.opcode) {
    case Opcode::kIadd:
    case Opcode::kIsub:
    case Opcode::kImul: {
        if (!check_int_write(ins.operands[0]) || !check_int_read(ins.operands[1]) ||
            !check_int_read(ins.operands[2])) {
            return false;
        }
        EmitRead(body, ins.operands[1]);
        EmitRead(body, ins.operands[2]);
        switch (ins.opcode) {
        case Opcode::kIadd:
            body.push_back(0x6A);
            break;
        case Opcode::kIsub:
            body.push_back(0x6B);
            break;
        case Opcode::kImul:
            body.push_back(0x6C);
            break;
        default:
            return false;
        }
        body.push_back(0x21); // local.set
        AppendUleb128(body, ins.operands[0].local_index);
        initialized[ins.operands[0].local_index] = true;
        return true;
    }
    case Opcode::kCmpLt:
    case Opcode::kCmpLte:
    case Opcode::kCmpGt:
    case Opcode::kCmpGte: {
        if (!check_cmp_write(ins.operands[0]) || !check_int_read(ins.operands[1]) ||
            !check_int_read(ins.operands[2])) {
            return false;
        }
        EmitRead(body, ins.operands[1]);
        EmitRead(body, ins.operands[2]);
        switch (ins.opcode) {
        case Opcode::kCmpLt:
            body.push_back(0x48);
            break;
        case Opcode::kCmpLte:
            body.push_back(0x4C);
            break;
        case Opcode::kCmpGt:
            body.push_back(0x4A);
            break;
        case Opcode::kCmpGte:
            body.push_back(0x4E);
            break;
        default:
            return false;
        }
        body.push_back(0x21); // local.set
        AppendUleb128(body, ins.operands[0].local_index);
        initialized[ins.operands[0].local_index] = true;
        return true;
    }
    case Opcode::kIneg: {
        if (!check_int_write(ins.operands[0]) || !check_int_read(ins.operands[1])) {
            return false;
        }
        body.push_back(0x41); // i32.const 0
        AppendSleb128(body, 0);
        EmitRead(body, ins.operands[1]);
        body.push_back(0x6B); // i32.sub
        body.push_back(0x21); // local.set
        AppendUleb128(body, ins.operands[0].local_index);
        initialized[ins.operands[0].local_index] = true;
        return true;
    }
    case Opcode::kAssign: {
        if (ins.operands[0].kind != ArgKind::kLocal || ins.operands[0].local_index >= local_count) {
            return false;
        }
        const std::uint64_t dst_type = var_raw_types[ins.operands[0].local_index];
        if (ins.operands[1].kind == ArgKind::kInt) {
            if (dst_type != kRawTypeInt) {
                return false;
            }
        } else if (ins.operands[1].kind == ArgKind::kLocal &&
                   ins.operands[1].local_index < local_count &&
                   initialized[ins.operands[1].local_index]) {
            if (var_raw_types[ins.operands[1].local_index] != dst_type) {
                return false;
            }
        } else {
            return false;
        }
        EmitRead(body, ins.operands[1]);
        body.push_back(0x21); // local.set
        AppendUleb128(body, ins.operands[0].local_index);
        initialized[ins.operands[0].local_index] = true;
        return true;
    }
    default:
        return false;
    }
}

} // namespace

std::optional<std::vector<std::uint8_t>> TranslatePackedFunction(const PackedFunctionView &fn,
                                                                 std::string *reject_reason) {
    auto fail = [&](const char *msg) -> std::optional<std::vector<std::uint8_t>> {
        if (reject_reason != nullptr) {
            *reject_reason = msg;
        }
        return std::nullopt;
    };

    if (fn.param_count != 1 || fn.var_raw_types.empty() || fn.var_raw_types[0] != kRawTypeInt) {
        return fail("bad param_count or non-int param");
    }

    for (std::size_t i = 1; i < fn.var_raw_types.size(); ++i) {
        if (fn.var_raw_types[i] != kRawTypeInt && fn.var_raw_types[i] != kRawTypeBool) {
            return fail("unsupported local type");
        }
    }

    std::vector<Instruction> insns;
    if (!DecodeInstructions(fn, insns, reject_reason)) {
        return std::nullopt;
    }

    if (insns.back().opcode != Opcode::kReturn) {
        return fail("last instruction is not RETURN");
    }

    // Check structured loop shape: at most one backward JMP paired with a matching JMPF exit.
    std::optional<std::pair<std::uint32_t, std::uint32_t>> loop_range;
    for (std::uint32_t idx = 0; idx < insns.size(); ++idx) {
        const auto &ins = insns[idx];
        if (ins.opcode == Opcode::kJmp) {
            if (ins.jump_index > idx || loop_range.has_value()) {
                return fail("non-loop or multiple JMP");
            }
            loop_range = {ins.jump_index, idx};
        }
    }

    std::optional<std::uint32_t> loop_exit_cond_idx;
    if (loop_range.has_value()) {
        const auto [loop_start, loop_back] = *loop_range;
        const std::uint32_t exit_target = loop_back + 1;
        for (std::uint32_t idx = loop_start; idx < loop_back; ++idx) {
            if (insns[idx].opcode == Opcode::kJmpF) {
                if (insns[idx].jump_index != exit_target || loop_exit_cond_idx.has_value()) {
                    return fail("JMPF target mismatch");
                }
                loop_exit_cond_idx = idx;
            }
        }
        if (!loop_exit_cond_idx.has_value()) {
            return fail("missing JMPF exit");
        }
    }

    for (std::uint32_t idx = 0; idx < insns.size(); ++idx) {
        if (insns[idx].opcode == Opcode::kJmpF &&
            (!loop_exit_cond_idx.has_value() || *loop_exit_cond_idx != idx)) {
            return fail("extra JMPF outside loop");
        }
        if (insns[idx].opcode == Opcode::kReturn && idx + 1 != insns.size()) {
            return fail("early RETURN");
        }
    }

    const auto local_count = static_cast<std::uint32_t>(fn.var_raw_types.size());
    std::vector<bool> initialized(local_count, false);
    initialized[0] = true; // Single i32 parameter.

    std::vector<std::uint8_t> body;
    const std::uint32_t extra_locals = local_count - 1;
    if (extra_locals > 0) {
        AppendUleb128(body, 1); // 1 local declaration group
        AppendUleb128(body, extra_locals);
        body.push_back(0x7F); // i32
    } else {
        AppendUleb128(body, 0); // 0 local declaration groups
    }

    for (std::uint32_t idx = 0; idx + 1 < insns.size(); ++idx) {
        if (loop_range.has_value() && idx == loop_range->first) {
            body.push_back(0x02); // block
            body.push_back(0x40); // void
            body.push_back(0x03); // loop
            body.push_back(0x40); // void
        }

        if (loop_exit_cond_idx.has_value() && idx == *loop_exit_cond_idx) {
            const Operand &cond = insns[idx].operands[0];
            if (cond.kind == ArgKind::kInt) {
                body.push_back(0x41);
                AppendSleb128(body, cond.int_value);
            } else if (cond.kind == ArgKind::kLocal && cond.local_index < local_count &&
                       initialized[cond.local_index]) {
                body.push_back(0x20);
                AppendUleb128(body, cond.local_index);
            } else {
                return std::nullopt;
            }
            body.push_back(0x45); // i32.eqz
            body.push_back(0x0D); // br_if 1 (exit block)
            AppendUleb128(body, 1);
            continue;
        }

        if (loop_range.has_value() && idx == loop_range->second) {
            body.push_back(0x0C); // br 0 (continue loop)
            AppendUleb128(body, 0);
            body.push_back(0x0B); // end loop
            body.push_back(0x0B); // end block
            continue;
        }

        if (!EmitInstruction(body, insns[idx], fn.var_raw_types, initialized)) {
            return fail("invalid instruction operands");
        }
    }

    const Operand &ret = insns.back().operands[0];
    if (ret.kind == ArgKind::kInt) {
        body.push_back(0x41);
        AppendSleb128(body, ret.int_value);
    } else if (ret.kind == ArgKind::kLocal && ret.local_index < local_count &&
               fn.var_raw_types[ret.local_index] == kRawTypeInt && initialized[ret.local_index]) {
        body.push_back(0x20);
        AppendUleb128(body, ret.local_index);
    } else {
        return fail("invalid RETURN operand");
    }
    body.push_back(0x0B); // end function

    std::vector<std::uint8_t> wasm = {0x00, 0x61, 0x73, 0x6D, 0x01, 0x00, 0x00, 0x00};

    // Type section: (i32) -> i32
    AppendSection(wasm, 1, {0x01, 0x60, 0x01, 0x7F, 0x01, 0x7F});
    // Function section: 1 func of type 0
    AppendSection(wasm, 3, {0x01, 0x00});
    // Export section: "run" -> func 0
    AppendSection(wasm, 7, {0x01, 0x03, 'r', 'u', 'n', 0x00, 0x00});
    // Code section
    std::vector<std::uint8_t> code_section;
    AppendUleb128(code_section, 1);
    AppendUleb128(code_section, static_cast<std::uint32_t>(body.size()));
    code_section.insert(code_section.end(), body.begin(), body.end());
    AppendSection(wasm, 10, code_section);

    return wasm;
}

} // namespace skyrim_wasm::runtime
