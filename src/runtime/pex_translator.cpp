#include "pex_translator.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace skyrim_wasm::runtime {
namespace {

constexpr std::uint64_t kRawTypeNone = 0;
constexpr std::uint64_t kRawTypeInt = 3;
constexpr std::uint64_t kRawTypeFloat = 4;
constexpr std::uint64_t kRawTypeBool = 5;

constexpr float kPapyrusFloatMinimum = 0.0001f;

enum class Opcode : std::uint8_t {
    kNop = 0,
    kIadd = 1,
    kFadd = 2,
    kIsub = 3,
    kFsub = 4,
    kImul = 5,
    kFmul = 6,
    kIdiv = 7,
    kFdiv = 8,
    kImod = 9,
    kNot = 10,
    kIneg = 11,
    kFneg = 12,
    kAssign = 13,
    kCast = 14,
    kCmpEq = 15,
    kCmpLt = 16,
    kCmpLte = 17,
    kCmpGt = 18,
    kCmpGte = 19,
    kJmp = 20,
    kJmpT = 21,
    kJmpF = 22,
    kCallMethod = 23,
    kCallParent = 24,
    kCallStatic = 25,
    kReturn = 26,
    kPropGet = 28,
    kPropSet = 29,
};

enum class ArgKind : std::uint8_t {
    kNone = 0,
    kString = 2,
    kInt = 3,
    kFloat = 4,
    kBool = 5,
    kLocal = 6,
    kMember = 7,
};

struct Operand {
    ArgKind kind{ArgKind::kNone};
    std::int32_t int_value{0};
    std::uint32_t float_bits{0};
    bool bool_value{false};
    std::uint32_t local_index{0};
    const char *string_value{nullptr};
};

struct Instruction {
    std::uint32_t bit_offset{0};
    Opcode opcode{Opcode::kNop};
    std::array<Operand, 3> operands{};
    std::uint32_t operand_count{0};
    std::uint32_t jump_bit_target{0};
    std::uint32_t jump_index{0};
    Operand call_arg0{};
    std::uint32_t call_argc{0};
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

bool IsSupportedScalarType(std::uint64_t raw_type) noexcept {
    return raw_type == kRawTypeInt || raw_type == kRawTypeFloat || raw_type == kRawTypeBool;
}

std::uint8_t WasmValType(std::uint64_t raw_type) noexcept {
    return raw_type == kRawTypeFloat ? 0x7D : 0x7F; // f32 or i32
}

bool ReadOperand(BitReader &reader, std::uint8_t local_bits, std::uint8_t member_bits,
                 Operand &out) noexcept {
    std::uint64_t type_raw = 0;
    if (!reader.read_bits(3, type_raw)) {
        return false;
    }

    switch (type_raw) {
    case 0: // kNone
        out.kind = ArgKind::kNone;
        return true;
    case 1:   // kIdentifier (62-bit shifted BSFixedString pointer)
    case 2: { // kString (62-bit shifted BSFixedString pointer)
        std::uint64_t shifted = 0;
        if (!reader.read_bits(62, shifted)) {
            return false;
        }
        out.kind = ArgKind::kString;
        out.string_value = reinterpret_cast<const char *>(shifted << 2U);
        return true;
    }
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
    case 4: { // kFloat (32 raw IEEE 754 bits)
        std::uint64_t bits = 0;
        if (!reader.read_bits(32, bits)) {
            return false;
        }
        out.kind = ArgKind::kFloat;
        out.float_bits = static_cast<std::uint32_t>(bits);
        return true;
    }
    case 5: { // kBool (1 raw bit)
        std::uint64_t bit = 0;
        if (!reader.read_bits(1, bit)) {
            return false;
        }
        out.kind = ArgKind::kBool;
        out.bool_value = (bit != 0);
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
    case 7: { // kMember
        std::uint64_t index = 0;
        if (member_bits > 32 || !reader.read_bits(member_bits, index)) {
            return false;
        }
        out.kind = ArgKind::kMember;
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

    if (fn.jump_target_bit_count > 32 ||
        (fn.num_instruction_bits > 0 && fn.instructions == nullptr)) {
        return fail("invalid stream header");
    }
    if (fn.num_instruction_bits == 0) {
        if (fn.return_raw_type == kRawTypeNone) {
            Instruction ret{};
            ret.bit_offset = 0;
            ret.opcode = Opcode::kReturn;
            ret.operand_count = 1;
            ret.operands[0].kind = ArgKind::kNone;
            out.push_back(ret);
            return true;
        }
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
        case Opcode::kFadd:
        case Opcode::kIsub:
        case Opcode::kFsub:
        case Opcode::kImul:
        case Opcode::kFmul:
        case Opcode::kIdiv:
        case Opcode::kFdiv:
        case Opcode::kImod:
        case Opcode::kCmpEq:
        case Opcode::kCmpLt:
        case Opcode::kCmpLte:
        case Opcode::kCmpGt:
        case Opcode::kCmpGte:
            ins.operand_count = 3;
            for (std::uint32_t i = 0; i < 3; ++i) {
                if (!ReadOperand(reader, fn.local_var_bit_count, fn.member_var_bit_count,
                                 ins.operands[i])) {
                    return fail("bad 3-arg operand");
                }
            }
            break;
        case Opcode::kNop:
            ins.operand_count = 0;
            break;
        case Opcode::kNot:
        case Opcode::kIneg:
        case Opcode::kFneg:
        case Opcode::kAssign:
        case Opcode::kCast:
            ins.operand_count = 2;
            for (std::uint32_t i = 0; i < 2; ++i) {
                if (!ReadOperand(reader, fn.local_var_bit_count, fn.member_var_bit_count,
                                 ins.operands[i])) {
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
        case Opcode::kJmpT:
        case Opcode::kJmpF: {
            ins.operand_count = 1;
            if (!ReadOperand(reader, fn.local_var_bit_count, fn.member_var_bit_count,
                             ins.operands[0])) {
                return fail("bad conditional jump operand");
            }
            std::uint64_t target = 0;
            if (!reader.read_bits(fn.jump_target_bit_count, target)) {
                return fail("truncated conditional jump target");
            }
            ins.jump_bit_target = static_cast<std::uint32_t>(target);
            break;
        }
        case Opcode::kCallMethod:
        case Opcode::kCallParent:
        case Opcode::kCallStatic: {
            std::uint64_t argc_raw = 0;
            if (!reader.read_bits(9, argc_raw) || argc_raw > 64) {
                return fail("bad call arg count");
            }
            const std::uint32_t fixed = (ins.opcode == Opcode::kCallParent) ? 2U : 3U;
            ins.operand_count = fixed;
            for (std::uint32_t i = 0; i < fixed; ++i) {
                if (!ReadOperand(reader, fn.local_var_bit_count, fn.member_var_bit_count,
                                 ins.operands[i])) {
                    return fail("bad call operand");
                }
            }
            ins.call_argc = static_cast<std::uint32_t>(argc_raw);
            for (std::uint32_t a = 0; a < ins.call_argc; ++a) {
                Operand arg{};
                if (!ReadOperand(reader, fn.local_var_bit_count, fn.member_var_bit_count, arg)) {
                    return fail("bad call arg");
                }
                if (a == 0) {
                    ins.call_arg0 = arg;
                }
            }
            break;
        }
        case Opcode::kPropGet:
        case Opcode::kPropSet:
            ins.operand_count = 3;
            for (std::uint32_t i = 0; i < 3; ++i) {
                if (!ReadOperand(reader, fn.local_var_bit_count, fn.member_var_bit_count,
                                 ins.operands[i])) {
                    return fail("bad property operand");
                }
            }
            break;
        case Opcode::kReturn:
            ins.operand_count = 1;
            if (!ReadOperand(reader, fn.local_var_bit_count, fn.member_var_bit_count,
                             ins.operands[0])) {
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
        if (fn.return_raw_type == kRawTypeNone && fn.num_instruction_bits == 0) {
            Instruction ret{};
            ret.bit_offset = 0;
            ret.opcode = Opcode::kReturn;
            ret.operand_count = 1;
            ret.operands[0].kind = ArgKind::kNone;
            out.push_back(ret);
            return true;
        }
        return fail("empty stream");
    }

    bool needs_implicit_return = (out.back().opcode != Opcode::kReturn);
    if (!needs_implicit_return) {
        for (const auto &ins : out) {
            if ((ins.opcode == Opcode::kJmp || ins.opcode == Opcode::kJmpT ||
                 ins.opcode == Opcode::kJmpF) &&
                ins.jump_bit_target == fn.num_instruction_bits) {
                needs_implicit_return = true;
                break;
            }
        }
    }
    if (fn.return_raw_type == kRawTypeNone && needs_implicit_return) {
        Instruction ret{};
        ret.bit_offset = fn.num_instruction_bits;
        ret.opcode = Opcode::kReturn;
        ret.operand_count = 1;
        ret.operands[0].kind = ArgKind::kNone;
        out.push_back(ret);
    }

    for (std::size_t idx = 0; idx < out.size(); ++idx) {
        auto &ins = out[idx];
        if (ins.opcode != Opcode::kJmp && ins.opcode != Opcode::kJmpT &&
            ins.opcode != Opcode::kJmpF) {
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
                          "unmatched jump target=%u (jbits=%u, nbits=%u) at idx=%zu bit=%u "
                          "(count=%zu)",
                          ins.jump_bit_target, fn.jump_target_bit_count, fn.num_instruction_bits,
                          idx, ins.bit_offset, out.size());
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

void AppendF32Const(std::vector<std::uint8_t> &buf, std::uint32_t bits) {
    buf.push_back(0x43); // f32.const
    buf.push_back(static_cast<std::uint8_t>(bits & 0xFFU));
    buf.push_back(static_cast<std::uint8_t>((bits >> 8U) & 0xFFU));
    buf.push_back(static_cast<std::uint8_t>((bits >> 16U) & 0xFFU));
    buf.push_back(static_cast<std::uint8_t>((bits >> 24U) & 0xFFU));
}

void AppendSection(std::vector<std::uint8_t> &wasm, std::uint8_t id,
                   const std::vector<std::uint8_t> &payload) {
    wasm.push_back(id);
    AppendUleb128(wasm, static_cast<std::uint32_t>(payload.size()));
    wasm.insert(wasm.end(), payload.begin(), payload.end());
}

using RequireImportFn = std::function<std::uint32_t(
    std::string_view, std::initializer_list<std::uint8_t>, std::optional<std::uint8_t>)>;

void EmitRead(std::vector<std::uint8_t> &body, const Operand &op,
              std::uint64_t expected_type = kRawTypeInt,
              const RequireImportFn *require_import = nullptr) {
    switch (op.kind) {
    case ArgKind::kInt:
        body.push_back(0x41); // i32.const
        AppendSleb128(body, op.int_value);
        break;
    case ArgKind::kFloat:
        AppendF32Const(body, op.float_bits);
        break;
    case ArgKind::kBool:
        body.push_back(0x41); // i32.const
        AppendSleb128(body, op.bool_value ? 1 : 0);
        break;
    case ArgKind::kLocal:
        body.push_back(0x20); // local.get
        AppendUleb128(body, op.local_index);
        break;
    case ArgKind::kMember:
        if (require_import != nullptr && op.local_index >= 2) {
            const std::uint32_t fn_idx =
                (expected_type == kRawTypeFloat)
                    ? (*require_import)("host_read_member_f32", {0x7F}, std::uint8_t{0x7D})
                    : (*require_import)("host_read_member_i32", {0x7F}, std::uint8_t{0x7F});
            body.push_back(0x41); // i32.const
            AppendSleb128(body, static_cast<std::int32_t>(op.local_index));
            body.push_back(0x10);
            AppendUleb128(body, fn_idx);
        }
        break;
    default:
        break;
    }
}

bool CheckTypedRead(const Operand &op, std::uint64_t expected_type,
                    std::span<const std::uint64_t> var_raw_types,
                    const std::vector<bool> &initialized, bool allow_member = false) {
    if (op.kind == ArgKind::kInt) {
        return expected_type == kRawTypeInt;
    }
    if (op.kind == ArgKind::kFloat) {
        return expected_type == kRawTypeFloat;
    }
    if (op.kind == ArgKind::kBool) {
        return expected_type == kRawTypeBool;
    }
    if (op.kind == ArgKind::kMember) {
        return allow_member && op.local_index >= 2 && IsSupportedScalarType(expected_type);
    }
    return op.kind == ArgKind::kLocal && op.local_index < var_raw_types.size() &&
           var_raw_types[op.local_index] == expected_type && initialized[op.local_index];
}

std::optional<std::uint64_t> GetOperandType(const Operand &op,
                                            std::span<const std::uint64_t> var_raw_types,
                                            const std::vector<bool> &initialized) {
    switch (op.kind) {
    case ArgKind::kInt:
        return kRawTypeInt;
    case ArgKind::kFloat:
        return kRawTypeFloat;
    case ArgKind::kBool:
        return kRawTypeBool;
    case ArgKind::kLocal:
        if (op.local_index < var_raw_types.size() && initialized[op.local_index]) {
            return var_raw_types[op.local_index];
        }
        return std::nullopt;
    default:
        return std::nullopt;
    }
}

bool EmitConditionAsI32(std::vector<std::uint8_t> &body, const Operand &cond,
                        std::span<const std::uint64_t> var_raw_types,
                        const std::vector<bool> &initialized) {
    const auto type = GetOperandType(cond, var_raw_types, initialized);
    if (!type.has_value()) {
        return false;
    }
    EmitRead(body, cond);
    if (*type == kRawTypeFloat) {
        AppendF32Const(body, std::bit_cast<std::uint32_t>(0.0f));
        body.push_back(0x5C); // f32.ne
    }
    return true;
}

bool EmitInstruction(std::vector<std::uint8_t> &body, const Instruction &ins,
                     std::span<const std::uint64_t> var_raw_types, std::vector<bool> &initialized,
                     const RequireImportFn *require_import = nullptr) {
    const auto local_count = static_cast<std::uint32_t>(var_raw_types.size());
    auto check_write = [&](const Operand &op, std::uint64_t expected_type) -> bool {
        return op.kind == ArgKind::kLocal && op.local_index < local_count &&
               var_raw_types[op.local_index] == expected_type;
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
        const bool allow_member = (require_import != nullptr);
        if (!check_write(ins.operands[0], kRawTypeInt) ||
            !CheckTypedRead(ins.operands[1], kRawTypeInt, var_raw_types, initialized,
                            allow_member) ||
            !CheckTypedRead(ins.operands[2], kRawTypeInt, var_raw_types, initialized,
                            allow_member)) {
            return false;
        }
        EmitRead(body, ins.operands[1], kRawTypeInt, require_import);
        EmitRead(body, ins.operands[2], kRawTypeInt, require_import);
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
    case Opcode::kIdiv: {
        const bool allow_member = (require_import != nullptr);
        if (!check_write(ins.operands[0], kRawTypeInt) ||
            !CheckTypedRead(ins.operands[1], kRawTypeInt, var_raw_types, initialized,
                            allow_member) ||
            !CheckTypedRead(ins.operands[2], kRawTypeInt, var_raw_types, initialized,
                            allow_member)) {
            return false;
        }
        // Guard against division by zero (skip store, matching OpenPapyrus) and INT32_MIN / -1.
        EmitRead(body, ins.operands[2], kRawTypeInt, require_import);
        body.push_back(0x04); // if (right != 0)
        body.push_back(0x40);

        EmitRead(body, ins.operands[1], kRawTypeInt, require_import);
        body.push_back(0x41);
        AppendSleb128(body, std::numeric_limits<std::int32_t>::min());
        body.push_back(0x46); // i32.eq

        EmitRead(body, ins.operands[2], kRawTypeInt, require_import);
        body.push_back(0x41);
        AppendSleb128(body, -1);
        body.push_back(0x46); // i32.eq

        body.push_back(0x71); // i32.and
        body.push_back(0x04); // if (left == INT32_MIN && right == -1)
        body.push_back(0x40);
        body.push_back(0x41);
        AppendSleb128(body, std::numeric_limits<std::int32_t>::min());
        body.push_back(0x21); // local.set
        AppendUleb128(body, ins.operands[0].local_index);
        body.push_back(0x05); // else
        EmitRead(body, ins.operands[1]);
        EmitRead(body, ins.operands[2]);
        body.push_back(0x6D); // i32.div_s
        body.push_back(0x21); // local.set
        AppendUleb128(body, ins.operands[0].local_index);
        body.push_back(0x0B); // end inner if

        body.push_back(0x0B); // end outer if
        initialized[ins.operands[0].local_index] = true;
        return true;
    }
    case Opcode::kImod: {
        const bool allow_member = (require_import != nullptr);
        if (!check_write(ins.operands[0], kRawTypeInt) ||
            !CheckTypedRead(ins.operands[1], kRawTypeInt, var_raw_types, initialized,
                            allow_member) ||
            !CheckTypedRead(ins.operands[2], kRawTypeInt, var_raw_types, initialized,
                            allow_member)) {
            return false;
        }
        // Guard against division by zero; WASM i32.rem_s(INT32_MIN, -1) evaluates to 0 without
        // trapping.
        EmitRead(body, ins.operands[2], kRawTypeInt, require_import);
        body.push_back(0x04); // if (right != 0)
        body.push_back(0x40);
        EmitRead(body, ins.operands[1], kRawTypeInt, require_import);
        EmitRead(body, ins.operands[2], kRawTypeInt, require_import);
        body.push_back(0x6F); // i32.rem_s
        body.push_back(0x21); // local.set
        AppendUleb128(body, ins.operands[0].local_index);
        body.push_back(0x0B); // end if
        initialized[ins.operands[0].local_index] = true;
        return true;
    }
    case Opcode::kFadd:
    case Opcode::kFsub:
    case Opcode::kFmul: {
        const bool allow_member = (require_import != nullptr);
        if (!check_write(ins.operands[0], kRawTypeFloat) ||
            !CheckTypedRead(ins.operands[1], kRawTypeFloat, var_raw_types, initialized,
                            allow_member) ||
            !CheckTypedRead(ins.operands[2], kRawTypeFloat, var_raw_types, initialized,
                            allow_member)) {
            return false;
        }
        EmitRead(body, ins.operands[1], kRawTypeFloat, require_import);
        EmitRead(body, ins.operands[2], kRawTypeFloat, require_import);
        switch (ins.opcode) {
        case Opcode::kFadd:
            body.push_back(0x92); // f32.add
            break;
        case Opcode::kFsub:
            body.push_back(0x93); // f32.sub
            break;
        case Opcode::kFmul:
            body.push_back(0x94); // f32.mul
            break;
        default:
            return false;
        }
        body.push_back(0x21); // local.set
        AppendUleb128(body, ins.operands[0].local_index);
        initialized[ins.operands[0].local_index] = true;
        return true;
    }
    case Opcode::kFdiv: {
        const bool allow_member = (require_import != nullptr);
        if (!check_write(ins.operands[0], kRawTypeFloat) ||
            !CheckTypedRead(ins.operands[1], kRawTypeFloat, var_raw_types, initialized,
                            allow_member) ||
            !CheckTypedRead(ins.operands[2], kRawTypeFloat, var_raw_types, initialized,
                            allow_member)) {
            return false;
        }
        // Match OpenPapyrus: skip store when !(fabs(right) >= FLOAT_MINIMUM).
        EmitRead(body, ins.operands[2], kRawTypeFloat, require_import);
        body.push_back(0x8B); // f32.abs
        AppendF32Const(body, std::bit_cast<std::uint32_t>(kPapyrusFloatMinimum));
        body.push_back(0x60); // f32.ge
        body.push_back(0x04); // if
        body.push_back(0x40);
        EmitRead(body, ins.operands[1], kRawTypeFloat, require_import);
        EmitRead(body, ins.operands[2], kRawTypeFloat, require_import);
        body.push_back(0x95); // f32.div
        body.push_back(0x21); // local.set
        AppendUleb128(body, ins.operands[0].local_index);
        body.push_back(0x0B); // end if
        initialized[ins.operands[0].local_index] = true;
        return true;
    }
    case Opcode::kNot: {
        if (!check_cmp_write(ins.operands[0])) {
            return false;
        }
        const auto src_type = GetOperandType(ins.operands[1], var_raw_types, initialized);
        if (!src_type.has_value()) {
            return false;
        }
        EmitRead(body, ins.operands[1]);
        if (*src_type == kRawTypeFloat) {
            AppendF32Const(body, std::bit_cast<std::uint32_t>(0.0f));
            body.push_back(0x5B); // f32.eq (0.0f / -0.0f -> 1, non-zero / NaN -> 0)
        } else {
            body.push_back(0x45); // i32.eqz
        }
        body.push_back(0x21); // local.set
        AppendUleb128(body, ins.operands[0].local_index);
        initialized[ins.operands[0].local_index] = true;
        return true;
    }
    case Opcode::kCmpEq: {
        if (!check_cmp_write(ins.operands[0])) {
            return false;
        }
        const auto left_type = GetOperandType(ins.operands[1], var_raw_types, initialized);
        const auto right_type = GetOperandType(ins.operands[2], var_raw_types, initialized);
        if (!left_type.has_value() || !right_type.has_value() || *left_type != *right_type) {
            return false;
        }
        EmitRead(body, ins.operands[1]);
        EmitRead(body, ins.operands[2]);
        if (*left_type == kRawTypeFloat) {
            // OpenPapyrus CompareVariables: fabs(left - right) <= FLOAT_MINIMUM.
            body.push_back(0x93); // f32.sub
            body.push_back(0x8B); // f32.abs
            AppendF32Const(body, std::bit_cast<std::uint32_t>(kPapyrusFloatMinimum));
            body.push_back(0x5F); // f32.le
        } else {
            body.push_back(0x46); // i32.eq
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
        if (!check_cmp_write(ins.operands[0])) {
            return false;
        }
        const auto left_type = GetOperandType(ins.operands[1], var_raw_types, initialized);
        const auto right_type = GetOperandType(ins.operands[2], var_raw_types, initialized);
        if (!left_type.has_value() || !right_type.has_value() || *left_type != *right_type ||
            *left_type == kRawTypeBool) {
            return false;
        }
        EmitRead(body, ins.operands[1]);
        EmitRead(body, ins.operands[2]);
        if (*left_type == kRawTypeFloat) {
            body.push_back(0x93); // f32.sub
            switch (ins.opcode) {
            case Opcode::kCmpLt:
                AppendF32Const(body, std::bit_cast<std::uint32_t>(-kPapyrusFloatMinimum));
                body.push_back(0x5D); // f32.lt
                break;
            case Opcode::kCmpLte:
                AppendF32Const(body, std::bit_cast<std::uint32_t>(kPapyrusFloatMinimum));
                body.push_back(0x5F); // f32.le
                break;
            case Opcode::kCmpGt:
                AppendF32Const(body, std::bit_cast<std::uint32_t>(kPapyrusFloatMinimum));
                body.push_back(0x5E); // f32.gt
                break;
            case Opcode::kCmpGte:
                AppendF32Const(body, std::bit_cast<std::uint32_t>(-kPapyrusFloatMinimum));
                body.push_back(0x60); // f32.ge
                break;
            default:
                return false;
            }
        } else {
            // OpenPapyrus compares the signed 32-bit wrapping difference against 0.
            body.push_back(0x6B); // i32.sub
            body.push_back(0x41); // i32.const
            body.push_back(0x00); // 0
            switch (ins.opcode) {
            case Opcode::kCmpLt:
                body.push_back(0x48); // i32.lt_s
                break;
            case Opcode::kCmpLte:
                body.push_back(0x4C); // i32.le_s
                break;
            case Opcode::kCmpGt:
                body.push_back(0x4A); // i32.gt_s
                break;
            case Opcode::kCmpGte:
                body.push_back(0x4E); // i32.ge_s
                break;
            default:
                return false;
            }
        }
        body.push_back(0x21); // local.set
        AppendUleb128(body, ins.operands[0].local_index);
        initialized[ins.operands[0].local_index] = true;
        return true;
    }
    case Opcode::kIneg: {
        if (!check_write(ins.operands[0], kRawTypeInt) ||
            !CheckTypedRead(ins.operands[1], kRawTypeInt, var_raw_types, initialized,
                            require_import != nullptr)) {
            return false;
        }
        body.push_back(0x41); // i32.const 0
        AppendSleb128(body, 0);
        EmitRead(body, ins.operands[1], kRawTypeInt, require_import);
        body.push_back(0x6B); // i32.sub
        body.push_back(0x21); // local.set
        AppendUleb128(body, ins.operands[0].local_index);
        initialized[ins.operands[0].local_index] = true;
        return true;
    }
    case Opcode::kFneg: {
        if (!check_write(ins.operands[0], kRawTypeFloat) ||
            !CheckTypedRead(ins.operands[1], kRawTypeFloat, var_raw_types, initialized,
                            require_import != nullptr)) {
            return false;
        }
        EmitRead(body, ins.operands[1], kRawTypeFloat, require_import);
        body.push_back(0x8C); // f32.neg
        body.push_back(0x21); // local.set
        AppendUleb128(body, ins.operands[0].local_index);
        initialized[ins.operands[0].local_index] = true;
        return true;
    }
    case Opcode::kNop:
        return true;
    case Opcode::kCast: {
        if (ins.operands[0].kind != ArgKind::kLocal || ins.operands[0].local_index >= local_count) {
            return false;
        }
        const std::uint64_t dst_type = var_raw_types[ins.operands[0].local_index];
        if (!IsSupportedScalarType(dst_type)) {
            return false;
        }
        const auto src_type = GetOperandType(ins.operands[1], var_raw_types, initialized);
        if (!src_type.has_value()) {
            return false;
        }
        EmitRead(body, ins.operands[1]);
        if (*src_type != dst_type) {
            if ((*src_type == kRawTypeInt || *src_type == kRawTypeBool) &&
                dst_type == kRawTypeFloat) {
                body.push_back(0xB2); // f32.convert_i32_s
            } else if (*src_type == kRawTypeFloat && dst_type == kRawTypeInt) {
                body.push_back(0xFC); // i32.trunc_sat_f32_s
                body.push_back(0x00);
            } else if (*src_type == kRawTypeInt && dst_type == kRawTypeBool) {
                body.push_back(0x41); // i32.const 0
                body.push_back(0x00);
                body.push_back(0x47); // i32.ne
            } else if (*src_type == kRawTypeFloat && dst_type == kRawTypeBool) {
                AppendF32Const(body, 0U);
                body.push_back(0x5C); // f32.ne
            } else if (*src_type != kRawTypeBool || dst_type != kRawTypeInt) {
                return false;
            }
        }
        body.push_back(0x21); // local.set
        AppendUleb128(body, ins.operands[0].local_index);
        initialized[ins.operands[0].local_index] = true;
        return true;
    }
    case Opcode::kAssign: {
        if (ins.operands[0].kind == ArgKind::kMember && ins.operands[0].local_index >= 2 &&
            require_import != nullptr) {
            const auto src_type = GetOperandType(ins.operands[1], var_raw_types, initialized);
            if (!src_type.has_value() || !IsSupportedScalarType(*src_type)) {
                return false;
            }
            const std::uint32_t fn_idx =
                (*src_type == kRawTypeFloat)
                    ? (*require_import)("host_write_member_f32", {0x7D, 0x7F}, std::nullopt)
                    : (*require_import)("host_write_member_i32", {0x7F, 0x7F}, std::nullopt);
            EmitRead(body, ins.operands[1], *src_type, require_import);
            body.push_back(0x41); // i32.const
            AppendSleb128(body, static_cast<std::int32_t>(ins.operands[0].local_index));
            body.push_back(0x10);
            AppendUleb128(body, fn_idx);
            return true;
        }
        if (ins.operands[0].kind != ArgKind::kLocal || ins.operands[0].local_index >= local_count) {
            return false;
        }
        const std::uint64_t dst_type = var_raw_types[ins.operands[0].local_index];
        if (!IsSupportedScalarType(dst_type) ||
            !CheckTypedRead(ins.operands[1], dst_type, var_raw_types, initialized,
                            require_import != nullptr)) {
            return false;
        }
        EmitRead(body, ins.operands[1], dst_type, require_import);
        body.push_back(0x21); // local.set
        AppendUleb128(body, ins.operands[0].local_index);
        initialized[ins.operands[0].local_index] = true;
        return true;
    }
    default:
        return false;
    }
}

struct LoopInfo {
    std::uint32_t start{0};
    std::uint32_t back{0};
    std::uint32_t exit_cond{0};
};

struct ControlFrame {
    enum class Kind {
        kLoop,
        kIf,
    };

    Kind kind{Kind::kIf};
    std::uint32_t end_index{0}; // For kLoop: loop_back; for kIf: end/else target index.
    std::uint32_t loop_start{0};
    std::uint32_t loop_exit_cond{0};
    bool in_else{false};
    std::vector<bool> before_init;
    std::vector<bool> then_end_init;
};

void AppendLocalsHeader(std::vector<std::uint8_t> &body,
                        std::span<const std::uint64_t> var_raw_types, std::uint16_t param_count) {
    std::vector<std::pair<std::uint32_t, std::uint8_t>> local_groups;
    for (std::size_t i = param_count; i < var_raw_types.size(); ++i) {
        const std::uint8_t vt = WasmValType(var_raw_types[i]);
        if (!local_groups.empty() && local_groups.back().second == vt) {
            ++local_groups.back().first;
        } else {
            local_groups.emplace_back(1, vt);
        }
    }
    AppendUleb128(body, static_cast<std::uint32_t>(local_groups.size()));
    for (const auto &[count, vt] : local_groups) {
        AppendUleb128(body, count);
        body.push_back(vt);
    }
}

bool EqualsIgnoreCase(std::string_view lhs, std::string_view rhs) noexcept {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        char a = lhs[i];
        char b = rhs[i];
        if (a >= 'A' && a <= 'Z') {
            a = static_cast<char>(a - 'A' + 'a');
        }
        if (b >= 'A' && b <= 'Z') {
            b = static_cast<char>(b - 'A' + 'a');
        }
        if (a != b) {
            return false;
        }
    }
    return true;
}

std::optional<std::int32_t> LookupActorValueIndex(const char *name) noexcept {
    if (name == nullptr) {
        return std::nullopt;
    }

    struct AvEntry {
        const char *name;
        std::int32_t index;
    };

    static constexpr AvEntry kTable[] = {
        {"OneHanded", 6},    {"TwoHanded", 7},    {"Marksman", 8},     {"Block", 9},
        {"Smithing", 10},    {"HeavyArmor", 11},  {"LightArmor", 12},  {"Pickpocket", 13},
        {"Lockpicking", 14}, {"Sneak", 15},       {"Alchemy", 16},     {"Speechcraft", 17},
        {"Alteration", 18},  {"Conjuration", 19}, {"Destruction", 20}, {"Illusion", 21},
        {"Restoration", 22}, {"Enchanting", 23},  {"Health", 24},      {"Magicka", 25},
        {"Stamina", 26},     {"SpeedMult", 30},   {"CarryWeight", 32}, {"DamageResist", 38},
        {"MagicResist", 43},
    };
    for (const auto &entry : kTable) {
        if (EqualsIgnoreCase(name, entry.name)) {
            return entry.index;
        }
    }
    return std::nullopt;
}

struct HostImportSpec {
    std::string_view name;
    std::vector<std::uint8_t> params;
    std::optional<std::uint8_t> result;
};

std::uint32_t Fnv1aLower32(std::string_view s) noexcept {
    std::uint32_t hash = 2166136261U;
    for (char ch : s) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
        hash ^= static_cast<std::uint8_t>(ch);
        hash *= 16777619U;
    }
    return hash;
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

    if (fn.var_raw_types.size() > 256 || fn.param_count > fn.var_raw_types.size() ||
        (fn.return_raw_type != kRawTypeNone && !IsSupportedScalarType(fn.return_raw_type))) {
        return fail("unsupported signature or variable count");
    }

    for (std::size_t i = 0; i < fn.param_count; ++i) {
        if (!IsSupportedScalarType(fn.var_raw_types[i])) {
            return fail("unsupported parameter type");
        }
    }

    std::vector<Instruction> insns;
    if (!DecodeInstructions(fn, insns, reject_reason)) {
        return std::nullopt;
    }

    if (insns.back().opcode != Opcode::kReturn) {
        return fail("last instruction is not RETURN");
    }

    const auto insn_count = static_cast<std::uint32_t>(insns.size());
    std::vector<LoopInfo> loops;
    std::vector<bool> is_loop_exit_cond(insn_count, false);

    for (std::uint32_t idx = 0; idx < insn_count; ++idx) {
        const auto &ins = insns[idx];
        if ((ins.opcode == Opcode::kJmpT || ins.opcode == Opcode::kJmpF) && ins.jump_index <= idx) {
            return fail("backward conditional jump");
        }
        if (ins.opcode == Opcode::kJmp && ins.jump_index <= idx) {
            if (ins.jump_index == idx) {
                return fail("self-loop JMP");
            }
            loops.push_back(LoopInfo{ins.jump_index, idx, 0});
        }
    }

    // Sort loops by start ascending, then back descending (outermost first).
    std::sort(loops.begin(), loops.end(), [](const LoopInfo &a, const LoopInfo &b) {
        if (a.start != b.start) {
            return a.start < b.start;
        }
        return a.back > b.back;
    });

    // Validate loop nesting and match each loop's exit conditional branch.
    for (std::size_t i = 0; i < loops.size(); ++i) {
        for (std::size_t j = i + 1; j < loops.size(); ++j) {
            const bool disjoint = loops[i].back < loops[j].start;
            const bool nested = loops[j].back < loops[i].back;
            if (!disjoint && !nested) {
                return fail("overlapping loops");
            }
        }
    }

    // Match innermost loops first so inner exit branches are claimed before outer loops.
    for (std::size_t i = loops.size(); i > 0; --i) {
        auto &loop = loops[i - 1];
        const std::uint32_t exit_target = loop.back + 1;
        bool found = false;
        for (std::uint32_t idx = loop.start; idx < loop.back; ++idx) {
            if ((insns[idx].opcode == Opcode::kJmpF || insns[idx].opcode == Opcode::kJmpT) &&
                !is_loop_exit_cond[idx] && insns[idx].jump_index == exit_target) {
                if (found) {
                    return fail("multiple loop exit branches");
                }
                loop.exit_cond = idx;
                is_loop_exit_cond[idx] = true;
                found = true;
            }
        }
        if (!found) {
            return fail("missing loop exit branch");
        }
    }

    const auto local_count = static_cast<std::uint32_t>(fn.var_raw_types.size());
    std::vector<bool> initialized(local_count, false);
    for (std::uint16_t i = 0; i < fn.param_count; ++i) {
        initialized[i] = true;
    }

    std::vector<std::uint8_t> body;
    AppendLocalsHeader(body, fn.var_raw_types, fn.param_count);

    std::vector<HostImportSpec> imports;
    RequireImportFn require_import = [&](std::string_view name,
                                         std::initializer_list<std::uint8_t> params,
                                         std::optional<std::uint8_t> result) -> std::uint32_t {
        for (std::size_t i = 0; i < imports.size(); ++i) {
            if (imports[i].name == name) {
                return static_cast<std::uint32_t>(i);
            }
        }
        imports.push_back(HostImportSpec{name, std::vector<std::uint8_t>(params), result});
        return static_cast<std::uint32_t>(imports.size() - 1);
    };

    auto can_write_call_dest = [&](const Operand &dst, std::uint64_t expected_type) -> bool {
        if (dst.kind == ArgKind::kNone) {
            return true;
        }
        return dst.kind == ArgKind::kLocal && dst.local_index < fn.var_raw_types.size() &&
               fn.var_raw_types[dst.local_index] == expected_type;
    };

    auto emit_call_dest = [&](const Operand &dst, std::uint64_t expected_type) -> bool {
        if (dst.kind == ArgKind::kNone) {
            body.push_back(0x1A); // drop
            return true;
        }
        if (dst.kind == ArgKind::kLocal && dst.local_index < fn.var_raw_types.size() &&
            fn.var_raw_types[dst.local_index] == expected_type) {
            initialized[dst.local_index] = true;
            body.push_back(0x21); // local.set
            AppendUleb128(body, dst.local_index);
            return true;
        }
        return false;
    };

    auto emit_call_method = [&](const Instruction &ins) -> bool {
        if (ins.operands[0].kind != ArgKind::kString || ins.operands[0].string_value == nullptr) {
            return false;
        }
        const bool is_self_receiver =
            (ins.operands[1].kind == ArgKind::kMember && ins.operands[1].local_index == 0) ||
            (ins.operands[1].kind == ArgKind::kString && ins.operands[1].string_value != nullptr &&
             EqualsIgnoreCase(ins.operands[1].string_value, "self"));
        const bool is_member_receiver =
            (ins.operands[1].kind == ArgKind::kMember && ins.operands[1].local_index >= 2);
        if (!is_self_receiver && !is_member_receiver) {
            return false;
        }

        auto emit_receiver_form_id = [&]() {
            if (is_self_receiver) {
                const std::uint32_t self_idx = require_import("host_self_form_id", {}, 0x7F);
                body.push_back(0x10);
                AppendUleb128(body, self_idx);
            } else {
                const std::uint32_t mem_idx = require_import("host_member_form_id", {0x7F}, 0x7F);
                body.push_back(0x41); // i32.const
                AppendSleb128(body, static_cast<std::int32_t>(ins.operands[1].local_index));
                body.push_back(0x10);
                AppendUleb128(body, mem_idx);
            }
        };

        const std::string_view method = ins.operands[0].string_value;

        // GlobalVariable getters (self on GlobalVariable, or any GlobalVariable mem(k) property)
        if ((is_member_receiver || EqualsIgnoreCase(fn.object_name, "GlobalVariable")) &&
            ins.call_argc == 0 &&
            (EqualsIgnoreCase(method, "GetValue") || EqualsIgnoreCase(method, "GetValueInt"))) {
            const bool as_int = EqualsIgnoreCase(method, "GetValueInt");
            const std::uint64_t ret_type = as_int ? kRawTypeInt : kRawTypeFloat;
            if (!can_write_call_dest(ins.operands[2], ret_type)) {
                return false;
            }
            const std::uint32_t fn_idx = require_import("host_read_global_f32", {0x7F}, 0x7D);
            emit_receiver_form_id();
            body.push_back(0x10);
            AppendUleb128(body, fn_idx);
            if (as_int) {
                body.push_back(0xA8); // i32.trunc_f32_s
            }
            return emit_call_dest(ins.operands[2], ret_type);
        }

        // Quest getters (self on Quest, or any Quest mem(k) property)
        if (is_member_receiver || EqualsIgnoreCase(fn.object_name, "Quest")) {
            if ((EqualsIgnoreCase(method, "GetCurrentStageID") ||
                 EqualsIgnoreCase(method, "GetStage")) &&
                ins.call_argc == 0 && can_write_call_dest(ins.operands[2], kRawTypeInt)) {
                const std::uint32_t fn_idx = require_import("host_get_quest_stage", {0x7F}, 0x7F);
                emit_receiver_form_id();
                body.push_back(0x10);
                AppendUleb128(body, fn_idx);
                return emit_call_dest(ins.operands[2], kRawTypeInt);
            }
            if ((EqualsIgnoreCase(method, "IsStageDone") ||
                 EqualsIgnoreCase(method, "GetStageDone")) &&
                ins.call_argc == 1 &&
                CheckTypedRead(ins.call_arg0, kRawTypeInt, fn.var_raw_types, initialized) &&
                can_write_call_dest(ins.operands[2], kRawTypeBool)) {
                const std::uint32_t fn_idx =
                    require_import("host_is_quest_stage_done", {0x7F, 0x7F}, 0x7F);
                emit_receiver_form_id();
                EmitRead(body, ins.call_arg0);
                body.push_back(0x10);
                AppendUleb128(body, fn_idx);
                return emit_call_dest(ins.operands[2], kRawTypeBool);
            }
            if (EqualsIgnoreCase(method, "IsCompleted") && ins.call_argc == 0 &&
                can_write_call_dest(ins.operands[2], kRawTypeBool)) {
                const std::uint32_t fn_idx =
                    require_import("host_is_quest_completed", {0x7F}, 0x7F);
                emit_receiver_form_id();
                body.push_back(0x10);
                AppendUleb128(body, fn_idx);
                return emit_call_dest(ins.operands[2], kRawTypeBool);
            }
            if (EqualsIgnoreCase(method, "Start") && ins.call_argc == 0 &&
                can_write_call_dest(ins.operands[2], kRawTypeBool)) {
                const std::uint32_t fn_idx = require_import("host_start_quest", {0x7F}, 0x7F);
                emit_receiver_form_id();
                body.push_back(0x10);
                AppendUleb128(body, fn_idx);
                return emit_call_dest(ins.operands[2], kRawTypeBool);
            }
        }

        // ObjectReference / Actor getters
        if ((is_member_receiver || EqualsIgnoreCase(fn.object_name, "ObjectReference") ||
             EqualsIgnoreCase(fn.object_name, "Actor")) &&
            EqualsIgnoreCase(method, "GetPositionZ") && ins.call_argc == 0 &&
            can_write_call_dest(ins.operands[2], kRawTypeFloat)) {
            const std::uint32_t fn_idx = require_import("host_get_ref_pos_z", {0x7F}, 0x7D);
            emit_receiver_form_id();
            body.push_back(0x10);
            AppendUleb128(body, fn_idx);
            return emit_call_dest(ins.operands[2], kRawTypeFloat);
        }

        if ((is_member_receiver || EqualsIgnoreCase(fn.object_name, "Actor")) &&
            EqualsIgnoreCase(method, "GetActorValue") && ins.call_argc == 1 &&
            ins.call_arg0.kind == ArgKind::kString &&
            can_write_call_dest(ins.operands[2], kRawTypeFloat)) {
            const auto av_index = LookupActorValueIndex(ins.call_arg0.string_value);
            if (!av_index.has_value()) {
                return false;
            }
            const std::uint32_t fn_idx = require_import("host_get_actor_value", {0x7F, 0x7F}, 0x7D);
            emit_receiver_form_id();
            body.push_back(0x41);
            AppendSleb128(body, *av_index);
            body.push_back(0x10);
            AppendUleb128(body, fn_idx);
            return emit_call_dest(ins.operands[2], kRawTypeFloat);
        }

        if ((is_member_receiver || EqualsIgnoreCase(fn.object_name, "Actor")) &&
            EqualsIgnoreCase(method, "IsOnMount") && ins.call_argc == 0 &&
            can_write_call_dest(ins.operands[2], kRawTypeBool)) {
            const std::uint32_t fn_idx = require_import("host_is_actor_on_mount", {0x7F}, 0x7F);
            emit_receiver_form_id();
            body.push_back(0x10);
            AppendUleb128(body, fn_idx);
            return emit_call_dest(ins.operands[2], kRawTypeBool);
        }

        return false;
    };

    auto emit_prop_get = [&](const Instruction &ins) -> bool {
        if (ins.operands[0].kind != ArgKind::kString || ins.operands[0].string_value == nullptr) {
            return false;
        }
        const bool is_self_receiver =
            (ins.operands[1].kind == ArgKind::kMember && ins.operands[1].local_index == 0) ||
            (ins.operands[1].kind == ArgKind::kString && ins.operands[1].string_value != nullptr &&
             EqualsIgnoreCase(ins.operands[1].string_value, "self"));
        const bool is_member_receiver =
            (ins.operands[1].kind == ArgKind::kMember && ins.operands[1].local_index >= 2);
        if (!is_self_receiver && !is_member_receiver) {
            return false;
        }
        const Operand &dst = ins.operands[2];
        if (dst.kind != ArgKind::kLocal || dst.local_index >= fn.var_raw_types.size()) {
            return false;
        }
        const std::uint64_t dst_type = fn.var_raw_types[dst.local_index];
        if (!IsSupportedScalarType(dst_type)) {
            return false;
        }
        const std::uint32_t prop_hash = Fnv1aLower32(ins.operands[0].string_value);
        if (is_self_receiver) {
            body.push_back(0x41); // i32.const 0 (active self object)
            AppendSleb128(body, 0);
        } else {
            const std::uint32_t mem_idx = require_import("host_member_form_id", {0x7F}, 0x7F);
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(ins.operands[1].local_index));
            body.push_back(0x10);
            AppendUleb128(body, mem_idx);
        }
        body.push_back(0x41); // i32.const prop_hash
        AppendSleb128(body, static_cast<std::int32_t>(prop_hash));
        const std::uint32_t fn_idx =
            (dst_type == kRawTypeFloat)
                ? require_import("host_prop_get_f32", {0x7F, 0x7F}, std::uint8_t{0x7D})
                : require_import("host_prop_get_i32", {0x7F, 0x7F}, std::uint8_t{0x7F});
        body.push_back(0x10);
        AppendUleb128(body, fn_idx);
        return emit_call_dest(dst, dst_type);
    };

    std::vector<ControlFrame> control_stack;
    std::size_t next_loop_idx = 0;

    auto max_nested_target = [&]() -> std::uint32_t {
        if (control_stack.empty()) {
            return insn_count;
        }
        return control_stack.back().end_index;
    };

    auto close_ended_ifs = [&](std::uint32_t target_idx) {
        while (!control_stack.empty() && control_stack.back().kind == ControlFrame::Kind::kIf &&
               control_stack.back().end_index == target_idx) {
            auto frame = std::move(control_stack.back());
            control_stack.pop_back();
            body.push_back(0x0B); // end if
            if (frame.in_else) {
                for (std::uint32_t v = 0; v < local_count; ++v) {
                    initialized[v] = frame.then_end_init[v] && initialized[v];
                }
            } else {
                initialized = std::move(frame.before_init);
            }
        }
    };

    auto emit_return_value = [&](const Operand &op, const char *err_msg) -> bool {
        if (fn.return_raw_type == kRawTypeNone) {
            if (op.kind == ArgKind::kNone) {
                return true;
            }
            if (op.kind == ArgKind::kLocal && op.local_index < fn.var_raw_types.size() &&
                fn.var_raw_types[op.local_index] == kRawTypeNone) {
                return true;
            }
            (void)fail(err_msg);
            return false;
        }
        if (!CheckTypedRead(op, fn.return_raw_type, fn.var_raw_types, initialized, true)) {
            (void)fail(err_msg);
            return false;
        }
        EmitRead(body, op, fn.return_raw_type, &require_import);
        return true;
    };

    for (std::uint32_t idx = 0; idx + 1 < insn_count; ++idx) {
        close_ended_ifs(idx);

        // Open any LoopFrames starting at idx.
        while (next_loop_idx < loops.size() && loops[next_loop_idx].start == idx) {
            const auto &loop = loops[next_loop_idx];
            if (loop.back > max_nested_target()) {
                return fail("loop crosses enclosing branch");
            }
            body.push_back(0x02); // block
            body.push_back(0x40); // void
            body.push_back(0x03); // loop
            body.push_back(0x40); // void
            ControlFrame frame{};
            frame.kind = ControlFrame::Kind::kLoop;
            frame.end_index = loop.back;
            frame.loop_start = loop.start;
            frame.loop_exit_cond = loop.exit_cond;
            control_stack.push_back(std::move(frame));
            ++next_loop_idx;
        }

        const auto &ins = insns[idx];

        // Loop exit conditional branch.
        if (is_loop_exit_cond[idx]) {
            // Find the enclosing loop whose exit_cond == idx.
            std::uint32_t depth = 0;
            bool matched_loop = false;
            for (std::size_t k = control_stack.size(); k > 0; --k) {
                auto &frame = control_stack[k - 1];
                if (frame.kind == ControlFrame::Kind::kLoop && frame.loop_exit_cond == idx) {
                    frame.before_init = initialized;
                    matched_loop = true;
                    break;
                }
                depth += (frame.kind == ControlFrame::Kind::kLoop) ? 2U : 1U;
            }
            if (!matched_loop) {
                return fail("unmatched loop exit branch");
            }
            if (!EmitConditionAsI32(body, ins.operands[0], fn.var_raw_types, initialized)) {
                return fail("invalid loop condition operand");
            }
            if (ins.opcode == Opcode::kJmpF) {
                body.push_back(0x45); // i32.eqz
            }
            body.push_back(0x0D); // br_if (loop block is at depth + 1)
            AppendUleb128(body, depth + 1);
            continue;
        }

        // Loop back-edge JMP.
        if (ins.opcode == Opcode::kJmp && ins.jump_index < idx) {
            if (control_stack.empty() || control_stack.back().kind != ControlFrame::Kind::kLoop ||
                control_stack.back().end_index != idx) {
                return fail("unstructured loop back edge");
            }
            initialized = std::move(control_stack.back().before_init);
            control_stack.pop_back();
            body.push_back(0x0C); // br 0 (continue loop)
            AppendUleb128(body, 0);
            body.push_back(0x0B); // end loop
            body.push_back(0x0B); // end block
            continue;
        }

        // Forward JMPT / JMPF (structured if).
        if (ins.opcode == Opcode::kJmpT || ins.opcode == Opcode::kJmpF) {
            const std::uint32_t target = ins.jump_index;
            if (target > max_nested_target()) {
                return fail("non-nested forward branch");
            }
            if (!EmitConditionAsI32(body, ins.operands[0], fn.var_raw_types, initialized)) {
                return fail("invalid branch condition operand");
            }
            if (target == idx + 1) {
                body.push_back(0x1A); // drop degenerate condition
                continue;
            }
            if (ins.opcode == Opcode::kJmpT) {
                body.push_back(0x45); // i32.eqz (enter `if` when false)
            }
            body.push_back(0x04); // if
            body.push_back(0x40); // void
            ControlFrame frame{};
            frame.kind = ControlFrame::Kind::kIf;
            frame.end_index = target;
            frame.in_else = false;
            frame.before_init = initialized;
            control_stack.push_back(std::move(frame));
            continue;
        }

        // Forward JMP (must be the `else` jump at the end of a `then` block).
        if (ins.opcode == Opcode::kJmp) {
            const std::uint32_t target = ins.jump_index;
            if (control_stack.empty() || control_stack.back().kind != ControlFrame::Kind::kIf ||
                control_stack.back().in_else || control_stack.back().end_index != idx + 1) {
                return fail("unstructured forward JMP");
            }
            std::uint32_t parent_limit = insn_count;
            if (control_stack.size() >= 2) {
                parent_limit = control_stack[control_stack.size() - 2].end_index;
            }
            if (target > parent_limit) {
                return fail("non-nested else branch");
            }
            auto &top = control_stack.back();
            body.push_back(0x05); // else
            top.in_else = true;
            top.then_end_init = std::move(initialized);
            initialized = top.before_init;
            top.end_index = target;
            continue;
        }

        if (ins.opcode == Opcode::kReturn) {
            if (!emit_return_value(ins.operands[0], "invalid early RETURN operand")) {
                return std::nullopt;
            }
            body.push_back(0x0F); // return
            continue;
        }

        if (ins.opcode == Opcode::kCallMethod && emit_call_method(ins)) {
            continue;
        }
        if (ins.opcode == Opcode::kPropGet && emit_prop_get(ins)) {
            continue;
        }

        if (ins.opcode == Opcode::kCallMethod || ins.opcode == Opcode::kCallParent ||
            ins.opcode == Opcode::kCallStatic || ins.opcode == Opcode::kPropGet ||
            ins.opcode == Opcode::kPropSet) {
            auto fmt_op = [](const Operand &op, char *out, std::size_t out_size) {
                switch (op.kind) {
                case ArgKind::kNone:
                    std::snprintf(out, out_size, "none");
                    break;
                case ArgKind::kString:
                    std::snprintf(out, out_size, "str(%s)",
                                  op.string_value != nullptr ? op.string_value : "");
                    break;
                case ArgKind::kLocal:
                    std::snprintf(out, out_size, "loc(%u)", op.local_index);
                    break;
                case ArgKind::kMember:
                    std::snprintf(out, out_size, "mem(%u)", op.local_index);
                    break;
                default:
                    std::snprintf(out, out_size, "k(%u)", static_cast<unsigned>(op.kind));
                    break;
                }
            };
            char op0[48]{};
            char op1[48]{};
            char op2[48]{};
            fmt_op(ins.operands[0], op0, sizeof(op0));
            fmt_op(ins.operands[1], op1, sizeof(op1));
            fmt_op(ins.operands[2], op2, sizeof(op2));
            char buf[192]{};
            std::snprintf(buf, sizeof(buf), "unsupported opcode %u at bit %u [%s, %s, %s, argc=%u]",
                          static_cast<unsigned>(ins.opcode), ins.bit_offset, op0, op1, op2,
                          ins.call_argc);
            return fail(buf);
        }

        if (!EmitInstruction(body, ins, fn.var_raw_types, initialized, &require_import)) {
            return fail("invalid instruction operands");
        }
    }

    close_ended_ifs(insn_count - 1);

    if (!control_stack.empty()) {
        return fail("unclosed control flow block");
    }

    const Operand &ret = insns.back().operands[0];
    if (!emit_return_value(ret, "invalid RETURN operand")) {
        return std::nullopt;
    }
    body.push_back(0x0B); // end function

    std::vector<std::uint8_t> wasm = {0x00, 0x61, 0x73, 0x6D, 0x01, 0x00, 0x00, 0x00};

    // Type section: type 0 = run(params...) -> result, types 1..K = host imports
    std::vector<std::uint8_t> type_section;
    AppendUleb128(type_section, static_cast<std::uint32_t>(1 + imports.size()));
    type_section.push_back(0x60);
    AppendUleb128(type_section, fn.param_count);
    for (std::uint16_t i = 0; i < fn.param_count; ++i) {
        type_section.push_back(WasmValType(fn.var_raw_types[i]));
    }
    if (fn.return_raw_type == kRawTypeNone) {
        AppendUleb128(type_section, 0);
    } else {
        AppendUleb128(type_section, 1);
        type_section.push_back(WasmValType(fn.return_raw_type));
    }
    for (const auto &imp : imports) {
        type_section.push_back(0x60);
        AppendUleb128(type_section, static_cast<std::uint32_t>(imp.params.size()));
        for (const auto p : imp.params) {
            type_section.push_back(p);
        }
        if (imp.result.has_value()) {
            AppendUleb128(type_section, 1);
            type_section.push_back(*imp.result);
        } else {
            AppendUleb128(type_section, 0);
        }
    }
    AppendSection(wasm, 1, type_section);

    if (!imports.empty()) {
        std::vector<std::uint8_t> import_section;
        AppendUleb128(import_section, static_cast<std::uint32_t>(imports.size()));
        for (std::size_t i = 0; i < imports.size(); ++i) {
            import_section.push_back(0x03);
            import_section.push_back('e');
            import_section.push_back('n');
            import_section.push_back('v');
            AppendUleb128(import_section, static_cast<std::uint32_t>(imports[i].name.size()));
            import_section.insert(import_section.end(), imports[i].name.begin(),
                                  imports[i].name.end());
            import_section.push_back(0x00); // func
            AppendUleb128(import_section, static_cast<std::uint32_t>(i + 1));
        }
        AppendSection(wasm, 2, import_section);
    }

    // Function section: 1 func of type 0
    AppendSection(wasm, 3, {0x01, 0x00});
    // Export section: "run" -> func imports.size()
    std::vector<std::uint8_t> export_section = {0x01, 0x03, 'r', 'u', 'n', 0x00};
    AppendUleb128(export_section, static_cast<std::uint32_t>(imports.size()));
    AppendSection(wasm, 7, export_section);
    // Code section
    std::vector<std::uint8_t> code_section;
    AppendUleb128(code_section, 1);
    AppendUleb128(code_section, static_cast<std::uint32_t>(body.size()));
    code_section.insert(code_section.end(), body.begin(), body.end());
    AppendSection(wasm, 10, code_section);

    return wasm;
}

bool EqualsAsciiCaseInsensitive(const char *lhs, const char *rhs) noexcept {
    if (lhs == nullptr || rhs == nullptr) {
        return false;
    }
    while (*lhs != '\0' && *rhs != '\0') {
        char a = *lhs++;
        char b = *rhs++;
        if (a >= 'A' && a <= 'Z') {
            a = static_cast<char>(a - 'A' + 'a');
        }
        if (b >= 'A' && b <= 'Z') {
            b = static_cast<char>(b - 'A' + 'a');
        }
        if (a != b) {
            return false;
        }
    }
    return *lhs == '\0' && *rhs == '\0';
}

std::vector<std::uint8_t> WrapFunctionBody(std::span<const std::uint64_t> param_types,
                                           std::uint64_t return_type,
                                           const std::vector<std::uint8_t> &body) {
    std::vector<std::uint8_t> wasm = {0x00, 0x61, 0x73, 0x6D, 0x01, 0x00, 0x00, 0x00};

    std::vector<std::uint8_t> type_section;
    AppendUleb128(type_section, 1);
    type_section.push_back(0x60);
    AppendUleb128(type_section, static_cast<std::uint32_t>(param_types.size()));
    for (const auto pt : param_types) {
        type_section.push_back(WasmValType(pt));
    }
    AppendUleb128(type_section, 1);
    type_section.push_back(WasmValType(return_type));
    AppendSection(wasm, 1, type_section);

    AppendSection(wasm, 3, {0x01, 0x00});
    AppendSection(wasm, 7, {0x01, 0x03, 'r', 'u', 'n', 0x00, 0x00});

    std::vector<std::uint8_t> code_section;
    AppendUleb128(code_section, 1);
    AppendUleb128(code_section, static_cast<std::uint32_t>(body.size()));
    code_section.insert(code_section.end(), body.begin(), body.end());
    AppendSection(wasm, 10, code_section);
    return wasm;
}

std::optional<LatentPlan> TranslateLatentFunction(const PackedFunctionView &fn,
                                                  std::string *reject_reason) {
    auto fail = [&](const char *msg) -> std::optional<LatentPlan> {
        if (reject_reason != nullptr) {
            *reject_reason = msg;
        }
        return std::nullopt;
    };

    if (fn.var_raw_types.empty() || fn.var_raw_types.size() > 256 ||
        fn.param_count > fn.var_raw_types.size() || !IsSupportedScalarType(fn.return_raw_type)) {
        return fail("unsupported latent signature");
    }
    for (const auto raw_type : fn.var_raw_types) {
        if (!IsSupportedScalarType(raw_type) && raw_type != 0) {
            return fail("unsupported local variable type");
        }
    }

    std::vector<Instruction> insns;
    if (!DecodeInstructions(fn, insns, reject_reason)) {
        return std::nullopt;
    }
    if (insns.size() < 2 || insns.back().opcode != Opcode::kReturn ||
        insns.back().operand_count != 1) {
        return fail("missing trailing RETURN");
    }

    std::optional<std::size_t> wait_idx;
    for (std::size_t i = 0; i + 1 < insns.size(); ++i) {
        const auto &ins = insns[i];
        if (ins.opcode == Opcode::kJmp || ins.opcode == Opcode::kJmpT ||
            ins.opcode == Opcode::kJmpF || ins.opcode == Opcode::kReturn) {
            return fail("control flow unsupported in latent lowering");
        }
        if (ins.opcode == Opcode::kCallStatic) {
            if (wait_idx.has_value()) {
                return fail("multiple CALLSTATIC calls");
            }
            if (ins.operands[0].kind != ArgKind::kString ||
                ins.operands[1].kind != ArgKind::kString ||
                !EqualsAsciiCaseInsensitive(ins.operands[0].string_value, "Utility") ||
                !EqualsAsciiCaseInsensitive(ins.operands[1].string_value, "Wait") ||
                ins.call_argc != 1 || ins.call_arg0.kind != ArgKind::kFloat) {
                return fail("unsupported CALLSTATIC target");
            }
            float secs = 0.0f;
            const std::uint32_t bits = ins.call_arg0.float_bits;
            std::memcpy(&secs, &bits, sizeof(secs));
            if (!(secs > 0.0f)) {
                return fail("Utility.Wait requires positive duration");
            }
            wait_idx = i;
        }
    }
    if (!wait_idx.has_value()) {
        return fail("no Utility.Wait call");
    }

    const std::size_t split = *wait_idx;
    const std::size_t var_count = fn.var_raw_types.size();
    std::vector<bool> initialized(var_count, false);
    for (std::uint16_t p = 0; p < fn.param_count; ++p) {
        initialized[p] = true;
    }

    std::vector<std::uint8_t> body1;
    AppendLocalsHeader(body1, fn.var_raw_types, fn.param_count);
    for (std::size_t i = 0; i < split; ++i) {
        if (!EmitInstruction(body1, insns[i], fn.var_raw_types, initialized)) {
            return fail("invalid pre-wait instruction");
        }
    }

    std::optional<std::uint32_t> retained_local;
    std::vector<bool> post_written(var_count, false);
    auto note_post_read = [&](const Operand &op) -> bool {
        if (op.kind != ArgKind::kLocal) {
            return true;
        }
        if (op.local_index >= var_count) {
            return false;
        }
        if (post_written[op.local_index]) {
            return true;
        }
        if (!retained_local.has_value()) {
            if (!initialized[op.local_index]) {
                return false;
            }
            retained_local = op.local_index;
            return true;
        }
        return op.local_index == *retained_local;
    };

    for (std::size_t i = split + 1; i + 1 < insns.size(); ++i) {
        const auto &ins = insns[i];
        for (std::uint32_t opi = 1; opi < ins.operand_count; ++opi) {
            if (!note_post_read(ins.operands[opi])) {
                return fail("post-wait requires single retained local");
            }
        }
        if (ins.operand_count >= 1 && ins.operands[0].kind == ArgKind::kLocal &&
            ins.operands[0].local_index < var_count) {
            post_written[ins.operands[0].local_index] = true;
        }
    }
    if (!note_post_read(insns.back().operands[0])) {
        return fail("post-wait RETURN requires single retained local");
    }

    const std::uint32_t ret_local_idx = retained_local.value_or(0);
    const std::uint64_t retained_type = fn.var_raw_types[ret_local_idx];

    Operand ret_op{};
    ret_op.kind = ArgKind::kLocal;
    ret_op.local_index = ret_local_idx;
    EmitRead(body1, ret_op);
    body1.push_back(0x0B);

    std::vector<std::uint64_t> stage2_vars{retained_type};
    std::vector<std::uint32_t> remap(var_count, 0);
    remap[ret_local_idx] = 0;
    for (std::size_t i = 0; i < var_count; ++i) {
        if (i != ret_local_idx) {
            remap[i] = static_cast<std::uint32_t>(stage2_vars.size());
            stage2_vars.push_back(fn.var_raw_types[i]);
        }
    }

    std::vector<bool> init2(stage2_vars.size(), false);
    init2[0] = true;
    std::vector<std::uint8_t> body2;
    AppendLocalsHeader(body2, stage2_vars, 1);

    auto remap_ins = [&](Instruction ins) {
        for (std::uint32_t k = 0; k < ins.operand_count; ++k) {
            if (ins.operands[k].kind == ArgKind::kLocal &&
                ins.operands[k].local_index < var_count) {
                ins.operands[k].local_index = remap[ins.operands[k].local_index];
            }
        }
        return ins;
    };

    for (std::size_t i = split + 1; i + 1 < insns.size(); ++i) {
        const auto remapped = remap_ins(insns[i]);
        if (!EmitInstruction(body2, remapped, stage2_vars, init2)) {
            return fail("invalid post-wait instruction");
        }
    }
    const auto ret_remapped = remap_ins(insns.back());
    if (!CheckTypedRead(ret_remapped.operands[0], fn.return_raw_type, stage2_vars, init2)) {
        return fail("invalid post-wait RETURN");
    }
    EmitRead(body2, ret_remapped.operands[0]);
    body2.push_back(0x0B);

    LatentPlan plan;
    plan.stage1_wasm =
        WrapFunctionBody(std::span<const std::uint64_t>{fn.var_raw_types.data(), fn.param_count},
                         retained_type, body1);
    const std::array<std::uint64_t, 1> s2_params{retained_type};
    plan.stage2_wasm = WrapFunctionBody(s2_params, fn.return_raw_type, body2);
    plan.retained_raw_type = retained_type;
    const std::uint32_t fbits = insns[split].call_arg0.float_bits;
    std::memcpy(&plan.wait_seconds, &fbits, sizeof(plan.wait_seconds));
    return plan;
}

void AppendLocalsHeader(std::vector<std::uint8_t> &body,
                        std::span<const std::uint64_t> var_raw_types, std::uint16_t param_count) {
    std::vector<std::pair<std::uint32_t, std::uint8_t>> local_groups;
    for (std::size_t i = param_count; i < var_raw_types.size(); ++i) {
        const std::uint8_t vt = WasmValType(var_raw_types[i]);
        if (!local_groups.empty() && local_groups.back().second == vt) {
            ++local_groups.back().first;
        } else {
            local_groups.emplace_back(1, vt);
        }
    }
    AppendUleb128(body, static_cast<std::uint32_t>(local_groups.size()));
    for (const auto &[count, vt] : local_groups) {
        AppendUleb128(body, count);
        body.push_back(vt);
    }
}

} // namespace skyrim_wasm::runtime
