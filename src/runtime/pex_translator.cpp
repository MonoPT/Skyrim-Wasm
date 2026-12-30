#include "pex_translator.h"

#ifdef SKYRIM_RUST_COMPILER
#include "rust_bridge.h"
#include <iterator>
#include <memory>
#include <stdexcept>
#endif

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace skyrim_wasm::runtime {
namespace {

constexpr std::uint64_t kRawTypeNone = 0;
constexpr std::uint64_t kRawTypeObject = 1;
constexpr std::uint64_t kRawTypeString = 2;
constexpr std::uint64_t kRawTypeInt = 3;
constexpr std::uint64_t kRawTypeFloat = 4;
constexpr std::uint64_t kRawTypeBool = 5;
constexpr std::uint64_t kRawTypeNoneArray = 10;
constexpr std::uint64_t kRawTypeObjectArray = 11;
constexpr std::uint64_t kRawTypeStringArray = 12;
constexpr std::uint64_t kRawTypeIntArray = 13;
constexpr std::uint64_t kRawTypeFloatArray = 14;
constexpr std::uint64_t kRawTypeBoolArray = 15;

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
    kStrCat = 27,
    kPropGet = 28,
    kPropSet = 29,
    kArrayCreate = 30,
    kArrayLength = 31,
    kArrayGetElement = 32,
    kArraySetElement = 33,
    kArrayFindElement = 34,
    kArrayRFindElement = 35,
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
    std::array<Operand, 4> operands{};
    std::uint32_t operand_count{0};
    std::uint32_t jump_bit_target{0};
    std::uint32_t jump_index{0};
    Operand call_arg0{};
    std::vector<Operand> call_args{};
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

bool IsObjectRawType(std::uint64_t raw_type) noexcept {
    return raw_type == kRawTypeObject || (raw_type >= 16 && (raw_type & 1ULL) == 0ULL);
}

bool IsArrayRawType(std::uint64_t raw_type) noexcept {
    return (raw_type >= kRawTypeNoneArray && raw_type <= kRawTypeBoolArray) ||
           (raw_type >= 16 && (raw_type & 1ULL) == 1ULL);
}

bool IsSupportedValueType(std::uint64_t raw_type) noexcept {
    return IsSupportedScalarType(raw_type) || raw_type == kRawTypeString ||
           IsObjectRawType(raw_type) || IsArrayRawType(raw_type);
}

std::uint64_t ArrayElementRawType(std::uint64_t array_raw_type) noexcept {
    if (array_raw_type >= kRawTypeNoneArray && array_raw_type <= kRawTypeBoolArray) {
        return array_raw_type - kRawTypeNoneArray;
    }
    if (array_raw_type >= 16 && (array_raw_type & 1ULL) == 1ULL) {
        return kRawTypeObject;
    }
    return kRawTypeNone;
}

std::optional<std::uint64_t> GetMemberRawType(const PackedFunctionView &fn,
                                              std::uint32_t member_index) noexcept {
    if (member_index == 0) {
        return kRawTypeObject;
    }
    if (member_index < 2) {
        return std::nullopt;
    }
    const std::size_t idx = static_cast<std::size_t>(member_index - 2);
    if (idx < fn.member_raw_types.size()) {
        return fn.member_raw_types[idx];
    }
    return std::nullopt;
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
            ins.call_args.reserve(ins.call_argc);
            for (std::uint32_t a = 0; a < ins.call_argc; ++a) {
                Operand arg{};
                if (!ReadOperand(reader, fn.local_var_bit_count, fn.member_var_bit_count, arg)) {
                    return fail("bad call arg");
                }
                if (a == 0) {
                    ins.call_arg0 = arg;
                }
                ins.call_args.push_back(arg);
            }
            break;
        }
        case Opcode::kStrCat:
        case Opcode::kPropGet:
        case Opcode::kPropSet:
        case Opcode::kArrayGetElement:
        case Opcode::kArraySetElement:
            ins.operand_count = 3;
            for (std::uint32_t i = 0; i < 3; ++i) {
                if (!ReadOperand(reader, fn.local_var_bit_count, fn.member_var_bit_count,
                                 ins.operands[i])) {
                    return fail("bad 3-arg string/property/array operand");
                }
            }
            break;
        case Opcode::kArrayCreate:
        case Opcode::kArrayLength:
            ins.operand_count = 2;
            for (std::uint32_t i = 0; i < 2; ++i) {
                if (!ReadOperand(reader, fn.local_var_bit_count, fn.member_var_bit_count,
                                 ins.operands[i])) {
                    return fail("bad 2-arg array operand");
                }
            }
            break;
        case Opcode::kArrayFindElement:
        case Opcode::kArrayRFindElement:
            ins.operand_count = 4;
            for (std::uint32_t i = 0; i < 4; ++i) {
                if (!ReadOperand(reader, fn.local_var_bit_count, fn.member_var_bit_count,
                                 ins.operands[i])) {
                    return fail("bad 4-arg array find operand");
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

    bool has_end_jump = false;
    for (const auto &ins : out) {
        if ((ins.opcode == Opcode::kJmp || ins.opcode == Opcode::kJmpT ||
             ins.opcode == Opcode::kJmpF) &&
            ins.jump_bit_target == fn.num_instruction_bits) {
            has_end_jump = true;
            break;
        }
    }
    const bool needs_implicit_return =
        (fn.return_raw_type == kRawTypeNone && out.back().opcode != Opcode::kReturn) ||
        has_end_jump;
    if (needs_implicit_return) {
        Instruction ret{};
        ret.bit_offset = fn.num_instruction_bits;
        ret.opcode = Opcode::kReturn;
        ret.operand_count = 1;
        if (fn.return_raw_type == kRawTypeInt) {
            ret.operands[0].kind = ArgKind::kInt;
            ret.operands[0].int_value = 0;
        } else if (fn.return_raw_type == kRawTypeFloat) {
            ret.operands[0].kind = ArgKind::kFloat;
            ret.operands[0].float_bits = 0;
        } else if (fn.return_raw_type == kRawTypeBool) {
            ret.operands[0].kind = ArgKind::kBool;
            ret.operands[0].bool_value = false;
        } else {
            ret.operands[0].kind = ArgKind::kNone;
        }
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
    case ArgKind::kNone:
        body.push_back(0x41); // i32.const 0
        AppendSleb128(body, 0);
        break;
    case ArgKind::kLocal:
        body.push_back(0x20); // local.get
        AppendUleb128(body, op.local_index);
        break;
    case ArgKind::kMember:
        if (op.local_index >= 2 && IsArrayRawType(expected_type)) {
            body.push_back(0x41); // negative member index handle for ResolveArrayPtr
            AppendSleb128(body, -static_cast<std::int32_t>(op.local_index));
        } else if (require_import != nullptr && (op.local_index == 0 || op.local_index >= 2)) {
            std::uint32_t fn_idx = 0;
            if (op.local_index == 0 || IsObjectRawType(expected_type)) {
                fn_idx = (*require_import)("host_read_member_obj", {0x7F}, std::uint8_t{0x7F});
            } else if (expected_type == kRawTypeFloat) {
                fn_idx = (*require_import)("host_read_member_f32", {0x7F}, std::uint8_t{0x7D});
            } else if (expected_type == kRawTypeString) {
                fn_idx = (*require_import)("host_read_member_str", {0x7F}, std::uint8_t{0x7F});
            } else {
                fn_idx = (*require_import)("host_read_member_i32", {0x7F}, std::uint8_t{0x7F});
            }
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
    if (op.kind == ArgKind::kNone) {
        return expected_type == kRawTypeString || IsObjectRawType(expected_type) ||
               IsArrayRawType(expected_type);
    }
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
        return allow_member && ((op.local_index == 0 && IsObjectRawType(expected_type)) ||
                                (op.local_index >= 2 && IsSupportedValueType(expected_type)));
    }
    return op.kind == ArgKind::kLocal && op.local_index < var_raw_types.size() &&
           (var_raw_types[op.local_index] == expected_type ||
            (IsObjectRawType(expected_type) && IsObjectRawType(var_raw_types[op.local_index]))) &&
           initialized[op.local_index];
}

std::optional<std::uint64_t> GetOperandType(const Operand &op,
                                            std::span<const std::uint64_t> var_raw_types,
                                            const std::vector<bool> &initialized,
                                            const PackedFunctionView *fn_view = nullptr) {
    switch (op.kind) {
    case ArgKind::kNone:
        return kRawTypeNone;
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
    case ArgKind::kMember:
        if (fn_view != nullptr) {
            return GetMemberRawType(*fn_view, op.local_index);
        }
        return std::nullopt;
    default:
        return std::nullopt;
    }
}

bool EmitConditionAsI32(std::vector<std::uint8_t> &body, const Operand &cond,
                        std::span<const std::uint64_t> var_raw_types,
                        const std::vector<bool> &initialized,
                        const PackedFunctionView *fn_view = nullptr,
                        const RequireImportFn *require_import = nullptr) {
    const auto type = GetOperandType(cond, var_raw_types, initialized, fn_view);
    if (!type.has_value()) {
        return false;
    }
    EmitRead(body, cond, *type, require_import);
    if (*type == kRawTypeFloat) {
        AppendF32Const(body, std::bit_cast<std::uint32_t>(0.0f));
        body.push_back(0x5C); // f32.ne
    } else if (*type != kRawTypeInt && *type != kRawTypeBool) {
        body.push_back(0x41); // i32.const 0
        body.push_back(0x00);
        body.push_back(0x47); // i32.ne
    }
    return true;
}

bool EmitInstruction(std::vector<std::uint8_t> &body, const Instruction &ins,
                     std::span<const std::uint64_t> var_raw_types, std::vector<bool> &initialized,
                     const RequireImportFn *require_import = nullptr,
                     const PackedFunctionView *fn_view = nullptr) {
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
        EmitRead(body, ins.operands[1], kRawTypeInt, require_import);
        EmitRead(body, ins.operands[2], kRawTypeInt, require_import);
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
        const auto src_type = GetOperandType(ins.operands[1], var_raw_types, initialized, fn_view);
        if (!src_type.has_value()) {
            return false;
        }
        EmitRead(body, ins.operands[1], *src_type, require_import);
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
        const auto left_type = GetOperandType(ins.operands[1], var_raw_types, initialized, fn_view);
        const auto right_type =
            GetOperandType(ins.operands[2], var_raw_types, initialized, fn_view);
        if (!left_type.has_value() || !right_type.has_value()) {
            return false;
        }
        const bool same_scalar_or_obj =
            (*left_type == *right_type &&
             (IsSupportedScalarType(*left_type) || IsObjectRawType(*left_type) ||
              IsArrayRawType(*left_type))) ||
            (IsObjectRawType(*left_type) && IsObjectRawType(*right_type));
        const bool is_handle_none_cmp =
            ((*left_type == kRawTypeNone &&
              (IsObjectRawType(*right_type) || IsArrayRawType(*right_type) ||
               *right_type == kRawTypeString)) ||
             (*right_type == kRawTypeNone &&
              (IsObjectRawType(*left_type) || IsArrayRawType(*left_type) ||
               *left_type == kRawTypeString)));
        if (!same_scalar_or_obj && !is_handle_none_cmp) {
            return false;
        }
        EmitRead(body, ins.operands[1], *left_type, require_import);
        EmitRead(body, ins.operands[2], *right_type, require_import);
        if (*left_type == kRawTypeFloat && *right_type == kRawTypeFloat) {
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
        const auto left_type = GetOperandType(ins.operands[1], var_raw_types, initialized, fn_view);
        const auto right_type =
            GetOperandType(ins.operands[2], var_raw_types, initialized, fn_view);
        if (!left_type.has_value() || !right_type.has_value() || *left_type != *right_type ||
            *left_type == kRawTypeBool) {
            return false;
        }
        EmitRead(body, ins.operands[1], *left_type, require_import);
        EmitRead(body, ins.operands[2], *right_type, require_import);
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
        const auto src_type = GetOperandType(ins.operands[1], var_raw_types, initialized, fn_view);
        if (!src_type.has_value()) {
            return false;
        }
        if (IsObjectRawType(dst_type) && (*src_type == kRawTypeNone || *src_type == dst_type)) {
            EmitRead(body, ins.operands[1], *src_type, require_import);
            body.push_back(0x21); // local.set
            AppendUleb128(body, ins.operands[0].local_index);
            initialized[ins.operands[0].local_index] = true;
            return true;
        }
        if (!IsSupportedScalarType(dst_type)) {
            return false;
        }
        EmitRead(body, ins.operands[1], *src_type, require_import);
        if (*src_type != dst_type) {
            if ((*src_type == kRawTypeInt || *src_type == kRawTypeBool) &&
                dst_type == kRawTypeFloat) {
                body.push_back(0xB2); // f32.convert_i32_s
            } else if (*src_type == kRawTypeFloat && dst_type == kRawTypeInt) {
                body.push_back(0xFC); // i32.trunc_sat_f32_s
                body.push_back(0x00);
            } else if ((*src_type == kRawTypeInt || IsObjectRawType(*src_type) ||
                        *src_type == kRawTypeString || IsArrayRawType(*src_type)) &&
                       dst_type == kRawTypeBool) {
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
        if (ins.operands[0].kind == ArgKind::kMember && ins.operands[0].local_index == 1 &&
            require_import != nullptr) {
            const auto src_type =
                GetOperandType(ins.operands[1], var_raw_types, initialized, fn_view);
            if (src_type.has_value() && *src_type == kRawTypeString) {
                const std::uint32_t fn_idx =
                    (*require_import)("host_write_member_str", {0x7F, 0x7F}, std::nullopt);
                body.push_back(0x41); // i32.const 1 (::State)
                AppendSleb128(body, 1);
                EmitRead(body, ins.operands[1], *src_type, require_import);
                body.push_back(0x10);
                AppendUleb128(body, fn_idx);
                return true;
            }
            return false;
        }
        if (ins.operands[0].kind == ArgKind::kMember && ins.operands[0].local_index >= 2 &&
            require_import != nullptr) {
            const auto src_type =
                GetOperandType(ins.operands[1], var_raw_types, initialized, fn_view);
            if (!src_type.has_value() ||
                (*src_type != kRawTypeNone && !IsSupportedScalarType(*src_type) &&
                 *src_type != kRawTypeString && !IsObjectRawType(*src_type) &&
                 !IsArrayRawType(*src_type))) {
                return false;
            }
            std::uint32_t fn_idx = 0;
            if (*src_type == kRawTypeFloat) {
                fn_idx = (*require_import)("host_write_member_f32", {0x7D, 0x7F}, std::nullopt);
            } else if (*src_type == kRawTypeString) {
                fn_idx = (*require_import)("host_write_member_str", {0x7F, 0x7F}, std::nullopt);
            } else if (IsArrayRawType(*src_type)) {
                fn_idx = (*require_import)("host_write_member_arr", {0x7F, 0x7F}, std::nullopt);
            } else if (*src_type == kRawTypeNone || IsObjectRawType(*src_type)) {
                fn_idx = (*require_import)("host_write_member_obj", {0x7F, 0x7F}, std::nullopt);
            } else {
                fn_idx = (*require_import)("host_write_member_i32", {0x7F, 0x7F}, std::nullopt);
            }
            if (*src_type == kRawTypeNone || *src_type == kRawTypeString ||
                IsObjectRawType(*src_type) || IsArrayRawType(*src_type)) {
                body.push_back(0x41); // i32.const member_index
                AppendSleb128(body, static_cast<std::int32_t>(ins.operands[0].local_index));
                EmitRead(body, ins.operands[1], *src_type, require_import);
            } else {
                EmitRead(body, ins.operands[1], *src_type, require_import);
                body.push_back(0x41); // i32.const member_index
                AppendSleb128(body, static_cast<std::int32_t>(ins.operands[0].local_index));
            }
            body.push_back(0x10);
            AppendUleb128(body, fn_idx);
            return true;
        }
        if (ins.operands[0].kind != ArgKind::kLocal || ins.operands[0].local_index >= local_count) {
            return false;
        }
        const std::uint64_t dst_type = var_raw_types[ins.operands[0].local_index];
        if (!IsSupportedValueType(dst_type) ||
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
                        std::span<const std::uint64_t> var_raw_types, std::uint16_t param_count,
                        std::uint32_t extra_i32_locals = 0) {
    std::vector<std::pair<std::uint32_t, std::uint8_t>> local_groups;
    for (std::size_t i = param_count; i < var_raw_types.size(); ++i) {
        const std::uint8_t vt = WasmValType(var_raw_types[i]);
        if (!local_groups.empty() && local_groups.back().second == vt) {
            ++local_groups.back().first;
        } else {
            local_groups.emplace_back(1, vt);
        }
    }
    if (extra_i32_locals > 0) {
        if (!local_groups.empty() && local_groups.back().second == 0x7F) {
            local_groups.back().first += extra_i32_locals;
        } else {
            local_groups.emplace_back(extra_i32_locals, 0x7F);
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

std::optional<ConstReturnValue> TryDecodeConstReturn(const PackedFunctionView &fn) {
    if (fn.instructions == nullptr || fn.num_instruction_bits < 9) {
        return std::nullopt;
    }
    BitReader reader(fn.instructions, fn.num_instruction_bits);
    std::uint64_t op_raw = 0;
    if (!reader.read_bits(6, op_raw) || op_raw != static_cast<std::uint64_t>(Opcode::kReturn)) {
        return std::nullopt;
    }
    Operand op{};
    if (!ReadOperand(reader, fn.local_var_bit_count, fn.member_var_bit_count, op)) {
        return std::nullopt;
    }
    ConstReturnValue res{};
    switch (op.kind) {
    case ArgKind::kString:
        res.raw_type = kRawTypeString;
        res.string_value = op.string_value != nullptr ? op.string_value : "";
        return res;
    case ArgKind::kInt:
        res.raw_type = kRawTypeInt;
        res.int_value = op.int_value;
        return res;
    case ArgKind::kFloat:
        res.raw_type = kRawTypeFloat;
        res.float_bits = op.float_bits;
        return res;
    case ArgKind::kBool:
        res.raw_type = kRawTypeBool;
        res.bool_value = op.bool_value;
        return res;
    case ArgKind::kMember:
        if (op.local_index < 2) {
            return std::nullopt;
        }
        res.is_member = true;
        res.member_index = op.local_index;
        return res;
    default:
        return std::nullopt;
    }
}

std::optional<std::vector<std::uint8_t>> TranslatePackedInternal(const PackedFunctionView &orig_fn,
                                                                 std::string *reject_reason,
                                                                 NativeCallFilter native_filter,
                                                                 void *native_filter_user_data,
                                                                 bool resumable_mode) {
    auto fail = [&](const char *msg) -> std::optional<std::vector<std::uint8_t>> {
        if (reject_reason != nullptr) {
            *reject_reason = msg;
        }
        return std::nullopt;
    };

    if (orig_fn.var_raw_types.size() > 256 || orig_fn.param_count > orig_fn.var_raw_types.size() ||
        (orig_fn.return_raw_type != kRawTypeNone &&
         !IsSupportedValueType(orig_fn.return_raw_type))) {
        return fail("unsupported signature or variable count");
    }

    for (std::size_t i = 0; i < orig_fn.param_count; ++i) {
        if (!IsSupportedValueType(orig_fn.var_raw_types[i])) {
            return fail("unsupported parameter type");
        }
    }

    std::vector<Instruction> insns;
    if (!DecodeInstructions(orig_fn, insns, reject_reason)) {
        return std::nullopt;
    }

    if (insns.back().opcode != Opcode::kReturn) {
        return fail("last instruction is not RETURN");
    }

    std::vector<std::uint64_t> shifted_vars;
    std::vector<std::string_view> shifted_type_names;
    PackedFunctionView fn = orig_fn;
    const std::uint32_t orig_local_count = static_cast<std::uint32_t>(orig_fn.var_raw_types.size());
    if (resumable_mode) {
        shifted_vars.reserve(orig_fn.var_raw_types.size() + 1);
        shifted_vars.push_back(kRawTypeInt); // local 0 = state_ptr
        shifted_vars.insert(shifted_vars.end(), orig_fn.var_raw_types.begin(),
                            orig_fn.var_raw_types.end());
        shifted_type_names.reserve(orig_fn.var_type_names.size() + 1);
        shifted_type_names.emplace_back();
        shifted_type_names.insert(shifted_type_names.end(), orig_fn.var_type_names.begin(),
                                  orig_fn.var_type_names.end());
        fn.var_raw_types = shifted_vars;
        fn.var_type_names = shifted_type_names;
        fn.param_count = 1;
        for (auto &ins : insns) {
            for (std::uint32_t k = 0; k < ins.operand_count; ++k) {
                if (ins.operands[k].kind == ArgKind::kLocal) {
                    ++ins.operands[k].local_index;
                }
            }
            if (ins.call_arg0.kind == ArgKind::kLocal) {
                ++ins.call_arg0.local_index;
            }
            for (auto &arg : ins.call_args) {
                if (arg.kind == ArgKind::kLocal) {
                    ++arg.local_index;
                }
            }
        }
    }

    const auto insn_count = static_cast<std::uint32_t>(insns.size());
    std::vector<LoopInfo> loops;
    std::vector<bool> is_loop_exit_cond(insn_count, false);
    bool try_structured = !resumable_mode;

    for (std::uint32_t idx = 0; idx < insn_count; ++idx) {
        const auto &ins = insns[idx];
        if ((ins.opcode == Opcode::kJmpT || ins.opcode == Opcode::kJmpF) && ins.jump_index <= idx) {
            try_structured = false;
            break;
        }
        if (ins.opcode == Opcode::kJmp && ins.jump_index <= idx) {
            if (ins.jump_index == idx) {
                try_structured = false;
                break;
            }
            loops.push_back(LoopInfo{ins.jump_index, idx, 0});
        }
    }

    if (try_structured) {
        // Sort loops by start ascending, then back descending (outermost first).
        std::sort(loops.begin(), loops.end(), [](const LoopInfo &a, const LoopInfo &b) {
            if (a.start != b.start) {
                return a.start < b.start;
            }
            return a.back > b.back;
        });

        // Validate loop nesting and match each loop's exit conditional branch.
        for (std::size_t i = 0; i < loops.size() && try_structured; ++i) {
            for (std::size_t j = i + 1; j < loops.size(); ++j) {
                const bool disjoint = loops[i].back < loops[j].start;
                const bool nested = loops[j].back < loops[i].back;
                if (!disjoint && !nested) {
                    try_structured = false;
                    break;
                }
            }
        }

        // Match innermost loops first so inner exit branches are claimed before outer loops.
        for (std::size_t i = loops.size(); i > 0 && try_structured; --i) {
            auto &loop = loops[i - 1];
            const std::uint32_t exit_target = loop.back + 1;
            bool found = false;
            for (std::uint32_t idx = loop.start; idx < loop.back; ++idx) {
                if ((insns[idx].opcode == Opcode::kJmpF || insns[idx].opcode == Opcode::kJmpT) &&
                    !is_loop_exit_cond[idx] && insns[idx].jump_index == exit_target) {
                    if (found) {
                        try_structured = false;
                        break;
                    }
                    loop.exit_cond = idx;
                    is_loop_exit_cond[idx] = true;
                    found = true;
                }
            }
            if (!found) {
                try_structured = false;
            }
        }
    }

    const auto local_count = static_cast<std::uint32_t>(fn.var_raw_types.size());
    std::vector<bool> initialized(local_count, false);
    for (std::uint16_t i = 0; i < fn.param_count; ++i) {
        initialized[i] = true;
    }

    std::vector<std::uint8_t> body;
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
        if (dst.kind == ArgKind::kNone ||
            (expected_type == kRawTypeNone && dst.kind == ArgKind::kLocal &&
             dst.local_index < fn.var_raw_types.size() &&
             fn.var_raw_types[dst.local_index] == kRawTypeNone)) {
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
            if (native_filter == nullptr && EqualsIgnoreCase(method, "Start") &&
                ins.call_argc == 0 && can_write_call_dest(ins.operands[2], kRawTypeBool)) {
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

    constexpr std::uint32_t kNativeArgsBase = 0;
    const std::uint32_t kStringPoolBase = resumable_mode ? 2560U : 1028U;
    constexpr std::uint32_t kStringPoolLimit = 32768;
    std::vector<std::uint8_t> string_pool;
    bool uses_native_call_memory = resumable_mode || (fn.return_raw_type == kRawTypeString);
    for (std::size_t i = 0; i < fn.param_count; ++i) {
        if (fn.var_raw_types[i] == kRawTypeString) {
            uses_native_call_memory = true;
            break;
        }
    }
    const bool initial_uses_mem = uses_native_call_memory;

    auto intern_string = [&](std::string_view text, std::uint32_t &out_ptr,
                             std::uint32_t &out_len) -> bool {
        if (text.size() > 4096 ||
            kStringPoolBase + string_pool.size() + text.size() + 1 > kStringPoolLimit) {
            return false;
        }
        out_ptr = kStringPoolBase + static_cast<std::uint32_t>(string_pool.size());
        out_len = static_cast<std::uint32_t>(text.size());
        string_pool.insert(string_pool.end(), text.begin(), text.end());
        string_pool.push_back(0);
        return true;
    };

    auto can_read_string_operand = [&](const Operand &op) -> bool {
        if (op.kind == ArgKind::kNone) {
            return true;
        }
        if (op.kind == ArgKind::kString && op.string_value != nullptr) {
            return true;
        }
        if (op.kind == ArgKind::kMember) {
            return GetMemberRawType(fn, op.local_index) == kRawTypeString;
        }
        return op.kind == ArgKind::kLocal && op.local_index < fn.var_raw_types.size() &&
               fn.var_raw_types[op.local_index] == kRawTypeString && initialized[op.local_index];
    };

    auto emit_string_handle = [&](const Operand &op) -> bool {
        if (op.kind == ArgKind::kNone) {
            body.push_back(0x41); // i32.const 0
            AppendSleb128(body, 0);
            return true;
        }
        if (op.kind == ArgKind::kString && op.string_value != nullptr) {
            const std::string_view sv(op.string_value);
            if (sv.empty()) {
                body.push_back(0x41);
                AppendSleb128(body, 0);
                return true;
            }
            uses_native_call_memory = true;
            std::uint32_t ptr = 0;
            std::uint32_t len = 0;
            if (!intern_string(sv, ptr, len)) {
                return false;
            }
            const std::int32_t handle = static_cast<std::int32_t>((ptr << 16U) | len);
            body.push_back(0x41);
            AppendSleb128(body, handle);
            return true;
        }
        if (op.kind == ArgKind::kMember && GetMemberRawType(fn, op.local_index) == kRawTypeString) {
            uses_native_call_memory = true;
            const std::uint32_t fn_idx = require_import("host_read_member_str", {0x7F}, 0x7F);
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(op.local_index));
            body.push_back(0x10);
            AppendUleb128(body, fn_idx);
            return true;
        }
        if (op.kind == ArgKind::kLocal && op.local_index < fn.var_raw_types.size() &&
            fn.var_raw_types[op.local_index] == kRawTypeString && initialized[op.local_index]) {
            body.push_back(0x20); // local.get
            AppendUleb128(body, op.local_index);
            return true;
        }
        return false;
    };

    auto get_array_elem_type = [&](const Operand &op) -> std::optional<std::uint64_t> {
        if (op.kind == ArgKind::kNone) {
            return kRawTypeNone;
        }
        if (op.kind == ArgKind::kLocal && op.local_index < fn.var_raw_types.size() &&
            initialized[op.local_index] && IsArrayRawType(fn.var_raw_types[op.local_index])) {
            return ArrayElementRawType(fn.var_raw_types[op.local_index]);
        }
        if (op.kind == ArgKind::kMember) {
            const auto mt = GetMemberRawType(fn, op.local_index);
            if (mt.has_value() && IsArrayRawType(*mt)) {
                return ArrayElementRawType(*mt);
            }
        }
        return std::nullopt;
    };

    auto emit_array_handle = [&](const Operand &op) -> bool {
        if (op.kind == ArgKind::kNone) {
            body.push_back(0x41);
            AppendSleb128(body, 0);
            return true;
        }
        if (op.kind == ArgKind::kLocal && op.local_index < fn.var_raw_types.size() &&
            initialized[op.local_index] && IsArrayRawType(fn.var_raw_types[op.local_index])) {
            body.push_back(0x20); // local.get
            AppendUleb128(body, op.local_index);
            return true;
        }
        if (op.kind == ArgKind::kMember) {
            const auto mt = GetMemberRawType(fn, op.local_index);
            if (mt.has_value() && IsArrayRawType(*mt)) {
                body.push_back(0x41);
                AppendSleb128(body, -static_cast<std::int32_t>(op.local_index));
                return true;
            }
        }
        return false;
    };

    auto emit_native_call = [&](const Instruction &ins, bool is_static, bool is_parent,
                                bool suspend_mode = false, std::uint32_t next_block_id = 0,
                                const char **out_reason = nullptr) -> bool {
        auto reject = [&](const char *msg) -> bool {
            if (out_reason != nullptr) {
                *out_reason = msg;
            }
            return false;
        };
        if (ins.call_argc > 32) {
            return reject("argc>32");
        }
        std::string_view class_name;
        std::string_view fn_name;
        bool receiver_is_self = false;
        bool is_local_receiver = false;
        std::uint32_t member_index = 0;

        if (is_static) {
            if (ins.operands[0].kind != ArgKind::kString ||
                ins.operands[0].string_value == nullptr ||
                ins.operands[1].kind != ArgKind::kString ||
                ins.operands[1].string_value == nullptr) {
                return false;
            }
            class_name = ins.operands[0].string_value;
            fn_name = ins.operands[1].string_value;
        } else if (is_parent) {
            if (ins.operands[0].kind != ArgKind::kString ||
                ins.operands[0].string_value == nullptr) {
                return false;
            }
            fn_name = ins.operands[0].string_value;
            receiver_is_self = true;
            class_name = fn.object_name;
        } else {
            if (ins.operands[0].kind != ArgKind::kString ||
                ins.operands[0].string_value == nullptr) {
                return false;
            }
            fn_name = ins.operands[0].string_value;
            receiver_is_self =
                (ins.operands[1].kind == ArgKind::kMember && ins.operands[1].local_index == 0) ||
                (ins.operands[1].kind == ArgKind::kString &&
                 ins.operands[1].string_value != nullptr &&
                 EqualsIgnoreCase(ins.operands[1].string_value, "self"));
            const bool is_member_receiver =
                (ins.operands[1].kind == ArgKind::kMember && ins.operands[1].local_index >= 2);
            is_local_receiver = (ins.operands[1].kind == ArgKind::kLocal &&
                                 ins.operands[1].local_index < fn.var_raw_types.size() &&
                                 initialized[ins.operands[1].local_index] &&
                                 IsObjectRawType(fn.var_raw_types[ins.operands[1].local_index]));
            if (!receiver_is_self && !is_member_receiver && !is_local_receiver) {
                return reject("bad_receiver");
            }
            if (receiver_is_self) {
                class_name = fn.object_name;
            } else if (is_local_receiver &&
                       ins.operands[1].local_index < fn.var_type_names.size()) {
                class_name = fn.var_type_names[ins.operands[1].local_index];
            }
            member_index =
                (is_member_receiver || is_local_receiver) ? ins.operands[1].local_index : 0U;
        }

        // Validate destination type (None, or supported value local).
        const Operand &dst = is_parent ? ins.operands[1] : ins.operands[2];
        std::uint64_t ret_raw_type = kRawTypeNone;
        std::uint32_t ret_kind = 3; // ScalarKind::None
        if (dst.kind == ArgKind::kNone ||
            (dst.kind == ArgKind::kLocal && dst.local_index < fn.var_raw_types.size() &&
             fn.var_raw_types[dst.local_index] == kRawTypeNone)) {
            ret_raw_type = kRawTypeNone;
            ret_kind = 3;
        } else if (dst.kind == ArgKind::kLocal && dst.local_index < fn.var_raw_types.size() &&
                   IsSupportedValueType(fn.var_raw_types[dst.local_index])) {
            ret_raw_type = fn.var_raw_types[dst.local_index];
            if (ret_raw_type == kRawTypeInt) {
                ret_kind = 0;
            } else if (ret_raw_type == kRawTypeFloat) {
                ret_kind = 1;
            } else if (ret_raw_type == kRawTypeBool) {
                ret_kind = 2;
            } else if (ret_raw_type == kRawTypeString) {
                ret_kind = 4;
            } else if (IsObjectRawType(ret_raw_type)) {
                ret_kind = 5;
            } else {
                ret_kind = 6; // Array
            }
        } else {
            return reject("bad_dst");
        }

        // Validate all call arguments before emitting any code.
        for (std::uint32_t a = 0; a < ins.call_argc; ++a) {
            const Operand &arg = ins.call_args[a];
            switch (arg.kind) {
            case ArgKind::kNone:
            case ArgKind::kInt:
            case ArgKind::kFloat:
            case ArgKind::kBool:
                break;
            case ArgKind::kString:
                if (arg.string_value == nullptr) {
                    return false;
                }
                break;
            case ArgKind::kLocal:
                if (arg.local_index >= fn.var_raw_types.size() || !initialized[arg.local_index] ||
                    !IsSupportedValueType(fn.var_raw_types[arg.local_index])) {
                    return false;
                }
                break;
            case ArgKind::kMember: {
                const auto mt = GetMemberRawType(fn, arg.local_index);
                if (!mt.has_value() || !IsSupportedValueType(*mt)) {
                    return reject("bad_member_arg");
                }
                break;
            }
            default:
                return reject("bad_arg_kind");
            }
        }

        if (!suspend_mode && native_filter != nullptr) {
            NativeCallQuery query{};
            query.is_static = is_static;
            query.is_parent = is_parent;
            query.class_name = class_name;
            query.member_index = member_index;
            query.receiver_is_self = receiver_is_self;
            query.fn_name = fn_name;
            if (!native_filter(native_filter_user_data, query)) {
                return false;
            }
        }

        uses_native_call_memory = true;

        std::uint32_t class_ptr = 0;
        std::uint32_t class_len = 0;
        if (is_static && !intern_string(class_name, class_ptr, class_len)) {
            return false;
        }
        std::uint32_t fn_ptr = 0;
        std::uint32_t fn_len = 0;
        if (!intern_string(fn_name, fn_ptr, fn_len)) {
            return false;
        }

        auto emit_i32_store = [&](std::uint32_t offset, auto &&emit_value) {
            body.push_back(0x41); // i32.const 0 (kNativeArgsBase)
            AppendSleb128(body, static_cast<std::int32_t>(kNativeArgsBase));
            emit_value();
            body.push_back(0x36); // i32.store
            body.push_back(0x02); // align=4
            AppendUleb128(body, offset);
        };

        for (std::uint32_t a = 0; a < ins.call_argc; ++a) {
            const Operand &arg = ins.call_args[a];
            const std::uint32_t slot = a * 16U;
            std::uint32_t arg_kind = 3;
            std::uint32_t str_ptr = 0;
            std::uint32_t str_len = 0;
            if (arg.kind == ArgKind::kInt) {
                arg_kind = 0;
            } else if (arg.kind == ArgKind::kFloat) {
                arg_kind = 1;
            } else if (arg.kind == ArgKind::kBool) {
                arg_kind = 2;
            } else if (arg.kind == ArgKind::kString) {
                arg_kind = 4;
                if (!intern_string(arg.string_value, str_ptr, str_len)) {
                    return false;
                }
            } else if (arg.kind == ArgKind::kLocal || arg.kind == ArgKind::kMember) {
                const std::uint64_t vt =
                    (arg.kind == ArgKind::kLocal)
                        ? fn.var_raw_types[arg.local_index]
                        : GetMemberRawType(fn, arg.local_index).value_or(kRawTypeNone);
                if (vt == kRawTypeInt) {
                    arg_kind = 0;
                } else if (vt == kRawTypeFloat) {
                    arg_kind = 1;
                } else if (vt == kRawTypeBool) {
                    arg_kind = 2;
                } else if (vt == kRawTypeString) {
                    arg_kind = 4;
                } else if (IsObjectRawType(vt)) {
                    arg_kind = 5;
                } else {
                    arg_kind = 6; // Array
                }
            }

            emit_i32_store(slot + 0U, [&]() {
                body.push_back(0x41);
                AppendSleb128(body, static_cast<std::int32_t>(arg_kind));
            });
            emit_i32_store(slot + 4U, [&]() {
                if (arg.kind == ArgKind::kInt) {
                    body.push_back(0x41);
                    AppendSleb128(body, arg.int_value);
                } else if (arg.kind == ArgKind::kFloat) {
                    body.push_back(0x41);
                    AppendSleb128(body, static_cast<std::int32_t>(arg.float_bits));
                } else if (arg.kind == ArgKind::kBool) {
                    body.push_back(0x41);
                    AppendSleb128(body, arg.bool_value ? 1 : 0);
                } else if (arg.kind == ArgKind::kString) {
                    body.push_back(0x41);
                    AppendSleb128(body, static_cast<std::int32_t>(str_ptr));
                } else if (arg.kind == ArgKind::kLocal) {
                    EmitRead(body, arg);
                    const std::uint64_t vt = fn.var_raw_types[arg.local_index];
                    if (vt == kRawTypeFloat) {
                        body.push_back(0xBC); // i32.reinterpret_f32
                    } else if (vt == kRawTypeString) {
                        body.push_back(0x41);
                        AppendSleb128(body, 16);
                        body.push_back(0x76); // i32.shr_u
                    }
                } else if (arg.kind == ArgKind::kMember) {
                    const std::uint64_t vt =
                        GetMemberRawType(fn, arg.local_index).value_or(kRawTypeNone);
                    if (vt == kRawTypeString) {
                        const std::uint32_t fn_idx =
                            require_import("host_read_member_str", {0x7F}, 0x7F);
                        body.push_back(0x41);
                        AppendSleb128(body, static_cast<std::int32_t>(arg.local_index));
                        body.push_back(0x10);
                        AppendUleb128(body, fn_idx);
                        body.push_back(0x41);
                        AppendSleb128(body, 16);
                        body.push_back(0x76); // i32.shr_u
                    } else if (IsArrayRawType(vt)) {
                        body.push_back(0x41); // negative member index handle for ResolveArrayPtr
                        AppendSleb128(body, -static_cast<std::int32_t>(arg.local_index));
                    } else {
                        EmitRead(body, arg, vt, &require_import);
                        if (vt == kRawTypeFloat) {
                            body.push_back(0xBC); // i32.reinterpret_f32
                        } else if (vt == kRawTypeBool) {
                            body.push_back(0x41);
                            AppendSleb128(body, 0);
                            body.push_back(0x47); // i32.ne
                        }
                    }
                } else {
                    body.push_back(0x41);
                    AppendSleb128(body, 0);
                }
            });
            emit_i32_store(slot + 8U, [&]() {
                const bool is_local_str = arg.kind == ArgKind::kLocal &&
                                          fn.var_raw_types[arg.local_index] == kRawTypeString;
                const bool is_member_str = arg.kind == ArgKind::kMember &&
                                           GetMemberRawType(fn, arg.local_index) == kRawTypeString;
                if (is_local_str || is_member_str) {
                    if (arg.kind == ArgKind::kLocal) {
                        EmitRead(body, arg);
                    } else {
                        const std::uint32_t fn_idx =
                            require_import("host_read_member_str", {0x7F}, 0x7F);
                        body.push_back(0x41);
                        AppendSleb128(body, static_cast<std::int32_t>(arg.local_index));
                        body.push_back(0x10);
                        AppendUleb128(body, fn_idx);
                    }
                    body.push_back(0x41);
                    AppendSleb128(body, 0xFFFF);
                    body.push_back(0x71); // i32.and
                } else {
                    body.push_back(0x41);
                    AppendSleb128(body, static_cast<std::int32_t>(str_len));
                }
            });
        }

        if (suspend_mode) {
            const std::uint32_t fn_idx = require_import(
                "host_suspend_call",
                {0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F}, std::nullopt);
            const std::int32_t orig_dst_local =
                (dst.kind == ArgKind::kLocal && dst.local_index >= 1)
                    ? static_cast<std::int32_t>(dst.local_index - 1U)
                    : -1;
            body.push_back(0x41);
            AppendSleb128(body, is_static ? 1 : 0);
            const std::int32_t rk =
                (ins.opcode == Opcode::kPropGet)
                    ? (receiver_is_self ? 4 : (is_local_receiver ? 6 : 5))
                    : (is_parent ? 2 : (receiver_is_self ? 0 : (is_local_receiver ? 3 : 1)));
            body.push_back(0x41);
            AppendSleb128(body, rk);
            if (is_local_receiver) {
                body.push_back(0x20); // local.get receiver object handle
                AppendUleb128(body, member_index);
            } else {
                body.push_back(0x41);
                AppendSleb128(body, static_cast<std::int32_t>(member_index));
            }
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(class_ptr));
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(class_len));
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(fn_ptr));
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(fn_len));
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(kNativeArgsBase));
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(ins.call_argc));
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(ret_kind));
            body.push_back(0x41);
            AppendSleb128(body, orig_dst_local);
            body.push_back(0x10);
            AppendUleb128(body, fn_idx);

            // Save next_block_id into state_ptr[0], orig_dst_local into state_ptr[8], and locals.
            body.push_back(0x20); // local.get 0 (state_ptr)
            AppendUleb128(body, 0);
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(next_block_id));
            body.push_back(0x36); // i32.store offset=0
            body.push_back(0x02);
            AppendUleb128(body, 0);

            body.push_back(0x20);
            AppendUleb128(body, 0);
            body.push_back(0x41);
            AppendSleb128(body, orig_dst_local);
            body.push_back(0x36); // i32.store offset=8
            body.push_back(0x02);
            AppendUleb128(body, 8);

            for (std::uint32_t li = 0; li < orig_local_count; ++li) {
                body.push_back(0x20);
                AppendUleb128(body, 0);
                body.push_back(0x20);
                AppendUleb128(body, li + 1U);
                const bool is_f32 = (orig_fn.var_raw_types[li] == kRawTypeFloat);
                body.push_back(is_f32 ? 0x38 : 0x36); // f32.store / i32.store
                body.push_back(0x02);
                AppendUleb128(body, 12U + li * 4U);
            }
            body.push_back(0x41); // i32.const 1 (SUSPENDED)
            AppendSleb128(body, 1);
            body.push_back(0x0F); // return
            return true;
        }

        if (is_static) {
            const std::uint32_t fn_idx = require_import(
                "host_call_native_static", {0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F}, 0x7F);
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(class_ptr));
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(class_len));
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(fn_ptr));
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(fn_len));
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(kNativeArgsBase));
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(ins.call_argc));
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(ret_kind));
            body.push_back(0x10);
            AppendUleb128(body, fn_idx);
        } else {
            const std::uint32_t fn_idx = require_import(
                "host_call_native_method", {0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F}, 0x7F);
            const std::int32_t rk =
                (ins.opcode == Opcode::kPropGet)
                    ? (receiver_is_self ? 4 : (is_local_receiver ? 6 : 5))
                    : (is_parent ? 2 : (receiver_is_self ? 0 : (is_local_receiver ? 3 : 1)));
            body.push_back(0x41);
            AppendSleb128(body, rk);
            if (is_local_receiver) {
                body.push_back(0x20); // local.get receiver object handle
                AppendUleb128(body, member_index);
            } else {
                body.push_back(0x41);
                AppendSleb128(body, static_cast<std::int32_t>(member_index));
            }
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(fn_ptr));
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(fn_len));
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(kNativeArgsBase));
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(ins.call_argc));
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(ret_kind));
            body.push_back(0x10);
            AppendUleb128(body, fn_idx);
        }

        if (ret_raw_type == kRawTypeFloat) {
            body.push_back(0xBE); // f32.reinterpret_i32
        }
        return emit_call_dest(dst, ret_raw_type);
    };

    auto emit_prop_get = [&](const Instruction &ins) -> bool {
        if (ins.operands[0].kind != ArgKind::kString || ins.operands[0].string_value == nullptr) {
            return false;
        }
        const bool is_self_receiver =
            (ins.operands[1].kind == ArgKind::kMember && ins.operands[1].local_index == 0) ||
            (ins.operands[1].kind == ArgKind::kString && ins.operands[1].string_value != nullptr &&
             EqualsIgnoreCase(ins.operands[1].string_value, "self"));
        const bool is_member_receiver = false;
        if (!is_self_receiver && !is_member_receiver) {
            return false;
        }
        const Operand &dst = ins.operands[2];
        if (dst.kind != ArgKind::kLocal || dst.local_index >= fn.var_raw_types.size()) {
            return false;
        }
        const std::uint64_t dst_type = fn.var_raw_types[dst.local_index];
        if (!IsSupportedScalarType(dst_type) && dst_type != kRawTypeString &&
            !IsObjectRawType(dst_type)) {
            return false;
        }
        if (native_filter != nullptr) {
            NativeCallQuery query{};
            query.is_prop_get = true;
            query.class_name = is_self_receiver ? fn.object_name : std::string_view{};
            query.member_index = is_member_receiver ? ins.operands[1].local_index : 0U;
            query.receiver_is_self = is_self_receiver;
            query.fn_name = ins.operands[0].string_value;
            if (!native_filter(native_filter_user_data, query)) {
                return false;
            }
        }
        if (dst_type == kRawTypeString) {
            uses_native_call_memory = true;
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
        std::uint32_t fn_idx = 0;
        if (dst_type == kRawTypeString) {
            fn_idx = require_import("host_prop_get_str", {0x7F, 0x7F}, std::uint8_t{0x7F});
        } else if (IsObjectRawType(dst_type)) {
            fn_idx = require_import("host_prop_get_obj", {0x7F, 0x7F}, std::uint8_t{0x7F});
        } else if (dst_type == kRawTypeFloat) {
            fn_idx = require_import("host_prop_get_f32", {0x7F, 0x7F}, std::uint8_t{0x7D});
        } else {
            fn_idx = require_import("host_prop_get_i32", {0x7F, 0x7F}, std::uint8_t{0x7F});
        }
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
        if (fn.return_raw_type == kRawTypeString && op.kind == ArgKind::kString) {
            uses_native_call_memory = true;
            if (!emit_string_handle(op)) {
                (void)fail(err_msg);
                return false;
            }
            return true;
        }
        if (!CheckTypedRead(op, fn.return_raw_type, fn.var_raw_types, initialized, true)) {
            (void)fail(err_msg);
            return false;
        }
        EmitRead(body, op, fn.return_raw_type, &require_import);
        return true;
    };

    auto emit_non_branch_insn = [&](const Instruction &ins) -> bool {
        if (ins.opcode == Opcode::kStrCat) {
            if (ins.operands[0].kind != ArgKind::kLocal ||
                ins.operands[0].local_index >= local_count ||
                fn.var_raw_types[ins.operands[0].local_index] != kRawTypeString ||
                !can_read_string_operand(ins.operands[1]) ||
                !can_read_string_operand(ins.operands[2])) {
                (void)fail("invalid STRCAT operands");
                return false;
            }
            uses_native_call_memory = true;
            const std::uint32_t fn_idx = require_import("host_strcat", {0x7F, 0x7F}, 0x7F);
            if (!emit_string_handle(ins.operands[1]) || !emit_string_handle(ins.operands[2])) {
                (void)fail("string pool exhausted in STRCAT");
                return false;
            }
            body.push_back(0x10);
            AppendUleb128(body, fn_idx);
            body.push_back(0x21); // local.set
            AppendUleb128(body, ins.operands[0].local_index);
            initialized[ins.operands[0].local_index] = true;
            return true;
        }

        if (ins.opcode == Opcode::kCmpEq && ins.operands[0].kind == ArgKind::kLocal &&
            ins.operands[0].local_index < local_count &&
            (fn.var_raw_types[ins.operands[0].local_index] == kRawTypeBool ||
             fn.var_raw_types[ins.operands[0].local_index] == kRawTypeInt) &&
            can_read_string_operand(ins.operands[1]) && can_read_string_operand(ins.operands[2])) {
            uses_native_call_memory = true;
            const std::uint32_t fn_idx =
                require_import("host_str_eq", {0x7F, 0x7F}, std::uint8_t{0x7F});
            if (!emit_string_handle(ins.operands[1]) || !emit_string_handle(ins.operands[2])) {
                (void)fail("string pool exhausted in string CMP_EQ");
                return false;
            }
            body.push_back(0x10);
            AppendUleb128(body, fn_idx);
            body.push_back(0x21); // local.set
            AppendUleb128(body, ins.operands[0].local_index);
            initialized[ins.operands[0].local_index] = true;
            return true;
        }

        if (ins.opcode == Opcode::kAssign && ins.operands[0].kind == ArgKind::kMember &&
            (ins.operands[0].local_index == 1 || ins.operands[0].local_index >= 2) &&
            ins.operands[1].kind == ArgKind::kString && ins.operands[1].string_value != nullptr) {
            uses_native_call_memory = true;
            const std::uint32_t fn_idx =
                require_import("host_write_member_str", {0x7F, 0x7F}, std::nullopt);
            body.push_back(0x41); // i32.const member_index
            AppendSleb128(body, static_cast<std::int32_t>(ins.operands[0].local_index));
            if (!emit_string_handle(ins.operands[1])) {
                (void)fail("string pool exhausted in member string ASSIGN");
                return false;
            }
            body.push_back(0x10);
            AppendUleb128(body, fn_idx);
            return true;
        }

        if (ins.opcode == Opcode::kAssign && ins.operands[0].kind == ArgKind::kLocal &&
            ins.operands[0].local_index < local_count &&
            fn.var_raw_types[ins.operands[0].local_index] == kRawTypeString) {
            if (!can_read_string_operand(ins.operands[1]) || !emit_string_handle(ins.operands[1])) {
                (void)fail("invalid string ASSIGN");
                return false;
            }
            body.push_back(0x21); // local.set
            AppendUleb128(body, ins.operands[0].local_index);
            initialized[ins.operands[0].local_index] = true;
            return true;
        }

        if (ins.opcode == Opcode::kCast && ins.operands[0].kind == ArgKind::kLocal &&
            ins.operands[0].local_index < local_count &&
            fn.var_raw_types[ins.operands[0].local_index] == kRawTypeString) {
            if (ins.operands[1].kind == ArgKind::kString) {
                if (!emit_string_handle(ins.operands[1])) {
                    (void)fail("string pool exhausted in string CAST");
                    return false;
                }
                body.push_back(0x21); // local.set
                AppendUleb128(body, ins.operands[0].local_index);
                initialized[ins.operands[0].local_index] = true;
                return true;
            }
            const auto src_type =
                GetOperandType(ins.operands[1], fn.var_raw_types, initialized, &fn);
            if (!src_type.has_value()) {
                char buf[128]{};
                std::snprintf(buf, sizeof(buf), "invalid CAST to string (k=%u idx=%u)",
                              static_cast<unsigned>(ins.operands[1].kind),
                              ins.operands[1].local_index);
                (void)fail(buf);
                return false;
            }
            uses_native_call_memory = true;
            if (*src_type == kRawTypeString) {
                EmitRead(body, ins.operands[1], kRawTypeString, &require_import);
            } else if (*src_type == kRawTypeNone) {
                std::uint32_t e_ptr = 0;
                std::uint32_t e_len = 0;
                if (!intern_string("", e_ptr, e_len)) {
                    (void)fail("string pool exhausted in none CAST");
                    return false;
                }
                body.push_back(0x41);
                AppendSleb128(body, static_cast<std::int32_t>((e_ptr << 16U) | e_len));
            } else if (*src_type == kRawTypeInt) {
                const std::uint32_t fn_idx = require_import("host_i32_to_str", {0x7F}, 0x7F);
                EmitRead(body, ins.operands[1], *src_type, &require_import);
                body.push_back(0x10);
                AppendUleb128(body, fn_idx);
            } else if (*src_type == kRawTypeFloat) {
                const std::uint32_t fn_idx = require_import("host_f32_to_str", {0x7D}, 0x7F);
                EmitRead(body, ins.operands[1], *src_type, &require_import);
                body.push_back(0x10);
                AppendUleb128(body, fn_idx);
            } else if (*src_type == kRawTypeBool) {
                std::uint32_t t_ptr = 0;
                std::uint32_t t_len = 0;
                std::uint32_t f_ptr = 0;
                std::uint32_t f_len = 0;
                if (!intern_string("True", t_ptr, t_len) || !intern_string("False", f_ptr, f_len)) {
                    (void)fail("string pool exhausted in bool CAST");
                    return false;
                }
                EmitRead(body, ins.operands[1], *src_type, &require_import);
                body.push_back(0x04); // if (result i32)
                body.push_back(0x7F);
                body.push_back(0x41);
                AppendSleb128(body, static_cast<std::int32_t>((t_ptr << 16U) | t_len));
                body.push_back(0x05); // else
                body.push_back(0x41);
                AppendSleb128(body, static_cast<std::int32_t>((f_ptr << 16U) | f_len));
                body.push_back(0x0B); // end
            } else if (IsObjectRawType(*src_type)) {
                const std::uint32_t fn_idx = require_import("host_obj_to_str", {0x7F}, 0x7F);
                EmitRead(body, ins.operands[1], *src_type, &require_import);
                body.push_back(0x10);
                AppendUleb128(body, fn_idx);
            } else {
                (void)fail("unsupported CAST to string");
                return false;
            }
            body.push_back(0x21); // local.set
            AppendUleb128(body, ins.operands[0].local_index);
            initialized[ins.operands[0].local_index] = true;
            return true;
        }

        if (ins.opcode == Opcode::kCast && ins.operands[0].kind == ArgKind::kLocal &&
            ins.operands[0].local_index < local_count &&
            IsObjectRawType(fn.var_raw_types[ins.operands[0].local_index])) {
            const auto src_type =
                GetOperandType(ins.operands[1], fn.var_raw_types, initialized, &fn);
            const std::uint64_t dst_type = fn.var_raw_types[ins.operands[0].local_index];
            if (src_type.has_value() && IsObjectRawType(*src_type) && *src_type != dst_type &&
                ins.operands[0].local_index < fn.var_type_names.size() &&
                !fn.var_type_names[ins.operands[0].local_index].empty()) {
                uses_native_call_memory = true;
                std::uint32_t t_ptr = 0;
                std::uint32_t t_len = 0;
                if (!intern_string(fn.var_type_names[ins.operands[0].local_index], t_ptr, t_len)) {
                    (void)fail("string pool exhausted in object CAST");
                    return false;
                }
                const std::uint32_t fn_idx =
                    require_import("host_obj_cast", {0x7F, 0x7F, 0x7F}, 0x7F);
                EmitRead(body, ins.operands[1], *src_type, &require_import);
                body.push_back(0x41);
                AppendSleb128(body, static_cast<std::int32_t>(t_ptr));
                body.push_back(0x41);
                AppendSleb128(body, static_cast<std::int32_t>(t_len));
                body.push_back(0x10);
                AppendUleb128(body, fn_idx);
                body.push_back(0x21); // local.set
                AppendUleb128(body, ins.operands[0].local_index);
                initialized[ins.operands[0].local_index] = true;
                return true;
            }
        }

        if (ins.opcode == Opcode::kArrayCreate) {
            if (ins.operands[0].kind != ArgKind::kLocal ||
                ins.operands[0].local_index >= local_count ||
                !IsArrayRawType(fn.var_raw_types[ins.operands[0].local_index]) ||
                !CheckTypedRead(ins.operands[1], kRawTypeInt, fn.var_raw_types, initialized,
                                true)) {
                (void)fail("invalid ARRAY_CREATE operands");
                return false;
            }
            const std::uint64_t elem_type =
                ArrayElementRawType(fn.var_raw_types[ins.operands[0].local_index]);
            if (elem_type != kRawTypeString && !IsSupportedScalarType(elem_type) &&
                !IsObjectRawType(elem_type)) {
                (void)fail("unsupported ARRAY_CREATE element type");
                return false;
            }
            const std::uint32_t fn_idx =
                require_import("host_array_create", {0x7F, 0x7F}, std::uint8_t{0x7F});
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(elem_type));
            EmitRead(body, ins.operands[1], kRawTypeInt, &require_import);
            body.push_back(0x10);
            AppendUleb128(body, fn_idx);
            body.push_back(0x21); // local.set
            AppendUleb128(body, ins.operands[0].local_index);
            initialized[ins.operands[0].local_index] = true;
            return true;
        }

        if (ins.opcode == Opcode::kArrayLength) {
            if (ins.operands[0].kind != ArgKind::kLocal ||
                ins.operands[0].local_index >= local_count ||
                fn.var_raw_types[ins.operands[0].local_index] != kRawTypeInt ||
                !get_array_elem_type(ins.operands[1]).has_value()) {
                (void)fail("invalid ARRAY_LENGTH operands");
                return false;
            }
            const std::uint32_t fn_idx =
                require_import("host_array_length", {0x7F}, std::uint8_t{0x7F});
            if (!emit_array_handle(ins.operands[1])) {
                (void)fail("invalid ARRAY_LENGTH source");
                return false;
            }
            body.push_back(0x10);
            AppendUleb128(body, fn_idx);
            body.push_back(0x21); // local.set
            AppendUleb128(body, ins.operands[0].local_index);
            initialized[ins.operands[0].local_index] = true;
            return true;
        }

        if (ins.opcode == Opcode::kArrayGetElement) {
            const auto arr_elem = get_array_elem_type(ins.operands[1]);
            if (ins.operands[0].kind != ArgKind::kLocal ||
                ins.operands[0].local_index >= local_count || !arr_elem.has_value() ||
                !CheckTypedRead(ins.operands[2], kRawTypeInt, fn.var_raw_types, initialized,
                                true)) {
                (void)fail("invalid ARRAY_GET_ELEMENT operands");
                return false;
            }
            const std::uint64_t dst_type = fn.var_raw_types[ins.operands[0].local_index];
            if ((dst_type != *arr_elem &&
                 !(IsObjectRawType(dst_type) && IsObjectRawType(*arr_elem))) ||
                (dst_type != kRawTypeString && !IsSupportedScalarType(dst_type) &&
                 !IsObjectRawType(dst_type))) {
                (void)fail("unsupported ARRAY_GET_ELEMENT type");
                return false;
            }
            if (dst_type == kRawTypeString) {
                uses_native_call_memory = true;
                const std::uint32_t fn_idx =
                    require_import("host_array_get_str", {0x7F, 0x7F}, std::uint8_t{0x7F});
                if (!emit_array_handle(ins.operands[1])) {
                    (void)fail("invalid ARRAY_GET_ELEMENT source");
                    return false;
                }
                EmitRead(body, ins.operands[2], kRawTypeInt, &require_import);
                body.push_back(0x10);
                AppendUleb128(body, fn_idx);
            } else {
                const std::uint32_t fn_idx =
                    require_import("host_array_get_i32", {0x7F, 0x7F, 0x7F}, std::uint8_t{0x7F});
                if (!emit_array_handle(ins.operands[1])) {
                    (void)fail("invalid ARRAY_GET_ELEMENT source");
                    return false;
                }
                EmitRead(body, ins.operands[2], kRawTypeInt, &require_import);
                const std::int32_t elem_kind =
                    (dst_type == kRawTypeInt)
                        ? 0
                        : ((dst_type == kRawTypeFloat) ? 1 : (IsObjectRawType(dst_type) ? 5 : 2));
                body.push_back(0x41);
                AppendSleb128(body, elem_kind);
                body.push_back(0x10);
                AppendUleb128(body, fn_idx);
                if (dst_type == kRawTypeFloat) {
                    body.push_back(0xBE); // f32.reinterpret_i32
                }
            }
            body.push_back(0x21); // local.set
            AppendUleb128(body, ins.operands[0].local_index);
            initialized[ins.operands[0].local_index] = true;
            return true;
        }

        if (ins.opcode == Opcode::kArraySetElement) {
            const auto arr_elem = get_array_elem_type(ins.operands[0]);
            if (!arr_elem.has_value() || !CheckTypedRead(ins.operands[1], kRawTypeInt,
                                                         fn.var_raw_types, initialized, true)) {
                (void)fail("invalid ARRAY_SET_ELEMENT operands");
                return false;
            }
            const std::uint64_t elem_type = *arr_elem;
            if (elem_type == kRawTypeString) {
                if (!can_read_string_operand(ins.operands[2])) {
                    (void)fail("invalid ARRAY_SET_ELEMENT string value");
                    return false;
                }
                uses_native_call_memory = true;
                const std::uint32_t fn_idx = require_import(
                    "host_array_set_str", {0x7F, 0x7F, 0x7F, 0x7F}, std::uint8_t{0x7F});
                body.push_back(0x41); // i32.const 1020 (scratch handle slot)
                AppendSleb128(body, 1020);
                if (!emit_string_handle(ins.operands[2])) {
                    (void)fail("invalid ARRAY_SET_ELEMENT string handle");
                    return false;
                }
                body.push_back(0x36); // i32.store
                body.push_back(0x02);
                AppendUleb128(body, 0);

                if (!emit_array_handle(ins.operands[0])) {
                    (void)fail("invalid ARRAY_SET_ELEMENT target");
                    return false;
                }
                EmitRead(body, ins.operands[1], kRawTypeInt, &require_import);
                body.push_back(0x41); // ptr = load(1020) >> 16
                AppendSleb128(body, 1020);
                body.push_back(0x28); // i32.load
                body.push_back(0x02);
                AppendUleb128(body, 0);
                body.push_back(0x41);
                AppendSleb128(body, 16);
                body.push_back(0x76); // i32.shr_u

                body.push_back(0x41); // len = load(1020) & 0xFFFF
                AppendSleb128(body, 1020);
                body.push_back(0x28); // i32.load
                body.push_back(0x02);
                AppendUleb128(body, 0);
                body.push_back(0x41);
                AppendSleb128(body, 0xFFFF);
                body.push_back(0x71); // i32.and

                body.push_back(0x10);
                AppendUleb128(body, fn_idx);
                body.push_back(0x1A); // drop
                return true;
            } else if (IsSupportedScalarType(elem_type) || IsObjectRawType(elem_type)) {
                if (!CheckTypedRead(ins.operands[2], elem_type, fn.var_raw_types, initialized,
                                    true)) {
                    (void)fail("invalid ARRAY_SET_ELEMENT scalar/object value");
                    return false;
                }
                const std::uint32_t fn_idx = require_import(
                    "host_array_set_i32", {0x7F, 0x7F, 0x7F, 0x7F}, std::uint8_t{0x7F});
                if (!emit_array_handle(ins.operands[0])) {
                    (void)fail("invalid ARRAY_SET_ELEMENT target");
                    return false;
                }
                EmitRead(body, ins.operands[1], kRawTypeInt, &require_import);
                const std::int32_t elem_kind =
                    (elem_type == kRawTypeInt)
                        ? 0
                        : ((elem_type == kRawTypeFloat) ? 1 : (IsObjectRawType(elem_type) ? 5 : 2));
                body.push_back(0x41);
                AppendSleb128(body, elem_kind);
                EmitRead(body, ins.operands[2], elem_type, &require_import);
                if (elem_type == kRawTypeFloat) {
                    body.push_back(0xBC); // i32.reinterpret_f32
                } else if (elem_type == kRawTypeBool) {
                    body.push_back(0x41);
                    AppendSleb128(body, 0);
                    body.push_back(0x47); // i32.ne
                }
                body.push_back(0x10);
                AppendUleb128(body, fn_idx);
                body.push_back(0x1A); // drop
                return true;
            } else {
                (void)fail("unsupported ARRAY_SET_ELEMENT type");
                return false;
            }
        }

        if (ins.opcode == Opcode::kArrayFindElement || ins.opcode == Opcode::kArrayRFindElement) {
            const auto arr_elem = get_array_elem_type(ins.operands[0]);
            if (!arr_elem.has_value() || ins.operands[1].kind != ArgKind::kLocal ||
                ins.operands[1].local_index >= local_count ||
                fn.var_raw_types[ins.operands[1].local_index] != kRawTypeInt ||
                !CheckTypedRead(ins.operands[3], kRawTypeInt, fn.var_raw_types, initialized,
                                true)) {
                (void)fail("invalid ARRAY_FINDELEMENT operands");
                return false;
            }
            const bool reverse = (ins.opcode == Opcode::kArrayRFindElement);
            const std::uint64_t elem_type = *arr_elem;
            if (elem_type == kRawTypeString) {
                if (!can_read_string_operand(ins.operands[2])) {
                    (void)fail("invalid ARRAY_FINDELEMENT string needle");
                    return false;
                }
                uses_native_call_memory = true;
                const std::uint32_t fn_idx = require_import(
                    "host_array_find_str", {0x7F, 0x7F, 0x7F, 0x7F, 0x7F}, std::uint8_t{0x7F});
                body.push_back(0x41);
                AppendSleb128(body, 1020);
                if (!emit_string_handle(ins.operands[2])) {
                    (void)fail("invalid ARRAY_FINDELEMENT string needle");
                    return false;
                }
                body.push_back(0x36); // i32.store
                body.push_back(0x02);
                AppendUleb128(body, 0);

                if (!emit_array_handle(ins.operands[0])) {
                    (void)fail("invalid ARRAY_FINDELEMENT source");
                    return false;
                }
                body.push_back(0x41); // ptr = load(1020) >> 16
                AppendSleb128(body, 1020);
                body.push_back(0x28);
                body.push_back(0x02);
                AppendUleb128(body, 0);
                body.push_back(0x41);
                AppendSleb128(body, 16);
                body.push_back(0x76); // i32.shr_u

                body.push_back(0x41); // len = load(1020) & 0xFFFF
                AppendSleb128(body, 1020);
                body.push_back(0x28);
                body.push_back(0x02);
                AppendUleb128(body, 0);
                body.push_back(0x41);
                AppendSleb128(body, 0xFFFF);
                body.push_back(0x71); // i32.and

                EmitRead(body, ins.operands[3], kRawTypeInt, &require_import);
                body.push_back(0x41);
                AppendSleb128(body, reverse ? 1 : 0);
                body.push_back(0x10);
                AppendUleb128(body, fn_idx);
                body.push_back(0x21); // local.set
                AppendUleb128(body, ins.operands[1].local_index);
                initialized[ins.operands[1].local_index] = true;
                return true;
            }
            if (!IsSupportedScalarType(elem_type) && !IsObjectRawType(elem_type)) {
                (void)fail("unsupported ARRAY_FINDELEMENT element type");
                return false;
            }
            if (!CheckTypedRead(ins.operands[2], elem_type, fn.var_raw_types, initialized, true)) {
                (void)fail("invalid ARRAY_FINDELEMENT needle");
                return false;
            }
            const std::uint32_t fn_idx = require_import(
                "host_array_find", {0x7F, 0x7F, 0x7F, 0x7F, 0x7F}, std::uint8_t{0x7F});
            if (!emit_array_handle(ins.operands[0])) {
                (void)fail("invalid ARRAY_FINDELEMENT source");
                return false;
            }
            const std::int32_t elem_kind =
                (elem_type == kRawTypeInt)
                    ? 0
                    : ((elem_type == kRawTypeFloat) ? 1 : (IsObjectRawType(elem_type) ? 5 : 2));
            body.push_back(0x41);
            AppendSleb128(body, elem_kind);
            EmitRead(body, ins.operands[2], elem_type, &require_import);
            if (elem_type == kRawTypeFloat) {
                body.push_back(0xBC); // i32.reinterpret_f32
            } else if (elem_type == kRawTypeBool) {
                body.push_back(0x41);
                AppendSleb128(body, 0);
                body.push_back(0x47); // i32.ne
            }
            EmitRead(body, ins.operands[3], kRawTypeInt, &require_import);
            body.push_back(0x41);
            AppendSleb128(body, reverse ? 1 : 0);
            body.push_back(0x10);
            AppendUleb128(body, fn_idx);
            body.push_back(0x21); // local.set
            AppendUleb128(body, ins.operands[1].local_index);
            initialized[ins.operands[1].local_index] = true;
            return true;
        }

        if (ins.opcode == Opcode::kCallMethod &&
            (emit_call_method(ins) || emit_native_call(ins, false, false))) {
            return true;
        }
        if (ins.opcode == Opcode::kCallParent && emit_native_call(ins, false, true)) {
            return true;
        }
        if (ins.opcode == Opcode::kCallStatic && emit_native_call(ins, true, false)) {
            return true;
        }
        if (ins.opcode == Opcode::kPropGet && emit_prop_get(ins)) {
            return true;
        }
        if (ins.opcode == Opcode::kPropSet) {
            if (ins.operands[0].kind != ArgKind::kString ||
                ins.operands[0].string_value == nullptr) {
                (void)fail("invalid PROPSET name");
                return false;
            }
            const bool is_self_receiver =
                (ins.operands[1].kind == ArgKind::kMember && ins.operands[1].local_index == 0) ||
                (ins.operands[1].kind == ArgKind::kString &&
                 ins.operands[1].string_value != nullptr &&
                 EqualsIgnoreCase(ins.operands[1].string_value, "self"));
            const bool is_local_receiver =
                (ins.operands[1].kind == ArgKind::kLocal &&
                 ins.operands[1].local_index < fn.var_raw_types.size() &&
                 initialized[ins.operands[1].local_index] &&
                 IsObjectRawType(fn.var_raw_types[ins.operands[1].local_index]));
            const bool is_member_receiver =
                (ins.operands[1].kind == ArgKind::kMember && ins.operands[1].local_index >= 2);
            if (!is_self_receiver && !is_local_receiver && !is_member_receiver) {
                (void)fail("invalid PROPSET receiver");
                return false;
            }
            std::optional<std::uint64_t> val_type;
            if (ins.operands[2].kind == ArgKind::kString) {
                val_type = kRawTypeString;
            } else {
                val_type = GetOperandType(ins.operands[2], fn.var_raw_types, initialized, &fn);
            }
            if (!val_type.has_value() ||
                (*val_type != kRawTypeNone && !IsSupportedValueType(*val_type))) {
                (void)fail("invalid PROPSET value");
                return false;
            }
            if (native_filter != nullptr) {
                NativeCallQuery query{};
                query.is_prop_set = true;
                query.class_name = is_self_receiver ? fn.object_name : std::string_view{};
                query.member_index =
                    (is_member_receiver || is_local_receiver) ? ins.operands[1].local_index : 0U;
                query.receiver_is_self = is_self_receiver;
                query.fn_name = ins.operands[0].string_value;
                if (!native_filter(native_filter_user_data, query)) {
                    (void)fail("PROPSET rejected by filter");
                    return false;
                }
            }
            uses_native_call_memory = true;
            std::uint32_t prop_ptr = 0;
            std::uint32_t prop_len = 0;
            if (!intern_string(ins.operands[0].string_value, prop_ptr, prop_len)) {
                (void)fail("string pool exhausted in PROPSET");
                return false;
            }
            const std::uint32_t fn_idx =
                require_import("host_prop_set", {0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F}, std::nullopt);

            if (*val_type == kRawTypeString) {
                body.push_back(0x41);
                AppendSleb128(body, 1020);
                if (!emit_string_handle(ins.operands[2])) {
                    (void)fail("invalid PROPSET string value");
                    return false;
                }
                body.push_back(0x36); // i32.store
                body.push_back(0x02);
                AppendUleb128(body, 0);
            }

            if (is_self_receiver) {
                // -1 distinguishes `self` from `None` (handle 0).
                body.push_back(0x41);
                AppendSleb128(body, -1);
            } else if (is_local_receiver) {
                body.push_back(0x20);
                AppendUleb128(body, ins.operands[1].local_index);
            } else {
                const std::uint32_t rd_idx = require_import("host_read_member_obj", {0x7F}, 0x7F);
                body.push_back(0x41);
                AppendSleb128(body, static_cast<std::int32_t>(ins.operands[1].local_index));
                body.push_back(0x10);
                AppendUleb128(body, rd_idx);
            }
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(prop_ptr));
            body.push_back(0x41);
            AppendSleb128(body, static_cast<std::int32_t>(prop_len));

            std::int32_t val_kind = 3; // None
            if (*val_type == kRawTypeInt) {
                val_kind = 0;
            } else if (*val_type == kRawTypeFloat) {
                val_kind = 1;
            } else if (*val_type == kRawTypeBool) {
                val_kind = 2;
            } else if (*val_type == kRawTypeString) {
                val_kind = 4;
            } else if (IsObjectRawType(*val_type)) {
                val_kind = 5;
            } else if (IsArrayRawType(*val_type)) {
                val_kind = 6;
            }
            body.push_back(0x41);
            AppendSleb128(body, val_kind);

            if (*val_type == kRawTypeString) {
                body.push_back(0x41);
                AppendSleb128(body, 1020);
                body.push_back(0x28);
                body.push_back(0x02);
                AppendUleb128(body, 0);
                body.push_back(0x41);
                AppendSleb128(body, 16);
                body.push_back(0x76); // ptr

                body.push_back(0x41);
                AppendSleb128(body, 1020);
                body.push_back(0x28);
                body.push_back(0x02);
                AppendUleb128(body, 0);
                body.push_back(0x41);
                AppendSleb128(body, 0xFFFF);
                body.push_back(0x71); // len
            } else {
                EmitRead(body, ins.operands[2], *val_type, &require_import);
                if (*val_type == kRawTypeFloat) {
                    body.push_back(0xBC); // i32.reinterpret_f32
                }
                body.push_back(0x41);
                AppendSleb128(body, 0);
            }
            body.push_back(0x10);
            AppendUleb128(body, fn_idx);
            return true;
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
            (void)fail(buf);
            return false;
        }

        if (!EmitInstruction(body, ins, fn.var_raw_types, initialized, &require_import, &fn)) {
            char buf[200]{};
            std::snprintf(buf, sizeof(buf),
                          "invalid instruction operands (op=%u at bit %u, k=[%u,%u,%u], "
                          "idx=[%u,%u,%u])",
                          static_cast<unsigned>(ins.opcode), ins.bit_offset,
                          static_cast<unsigned>(ins.operands[0].kind),
                          static_cast<unsigned>(ins.operands[1].kind),
                          static_cast<unsigned>(ins.operands[2].kind), ins.operands[0].local_index,
                          ins.operands[1].local_index, ins.operands[2].local_index);
            (void)fail(buf);
            return false;
        }
        return true;
    };

    bool structured_ok = false;
    bool structured_cfg_failed = false;
    if (try_structured) {
        AppendLocalsHeader(body, fn.var_raw_types, fn.param_count);
        for (std::uint32_t idx = 0; idx + 1 < insn_count; ++idx) {
            close_ended_ifs(idx);

            while (next_loop_idx < loops.size() && loops[next_loop_idx].start == idx) {
                const auto &loop = loops[next_loop_idx];
                if (loop.back > max_nested_target()) {
                    structured_cfg_failed = true;
                    break;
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
            if (structured_cfg_failed) {
                break;
            }

            const auto &ins = insns[idx];

            if (is_loop_exit_cond[idx]) {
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
                    structured_cfg_failed = true;
                    break;
                }
                if (!EmitConditionAsI32(body, ins.operands[0], fn.var_raw_types, initialized, &fn,
                                        &require_import)) {
                    return fail("invalid loop condition operand");
                }
                if (ins.opcode == Opcode::kJmpF) {
                    body.push_back(0x45); // i32.eqz
                }
                body.push_back(0x0D); // br_if
                AppendUleb128(body, depth + 1);
                continue;
            }

            if (ins.opcode == Opcode::kJmp && ins.jump_index < idx) {
                if (control_stack.empty() ||
                    control_stack.back().kind != ControlFrame::Kind::kLoop ||
                    control_stack.back().end_index != idx) {
                    structured_cfg_failed = true;
                    break;
                }
                initialized = std::move(control_stack.back().before_init);
                control_stack.pop_back();
                body.push_back(0x0C); // br 0
                AppendUleb128(body, 0);
                body.push_back(0x0B); // end loop
                body.push_back(0x0B); // end block
                continue;
            }

            if (ins.opcode == Opcode::kJmpT || ins.opcode == Opcode::kJmpF) {
                const std::uint32_t target = ins.jump_index;
                if (target > max_nested_target()) {
                    structured_cfg_failed = true;
                    break;
                }
                if (!EmitConditionAsI32(body, ins.operands[0], fn.var_raw_types, initialized, &fn,
                                        &require_import)) {
                    return fail("invalid branch condition operand");
                }
                if (target == idx + 1) {
                    body.push_back(0x1A); // drop
                    continue;
                }
                if (ins.opcode == Opcode::kJmpT) {
                    body.push_back(0x45); // i32.eqz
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

            if (ins.opcode == Opcode::kJmp) {
                const std::uint32_t target = ins.jump_index;
                if (control_stack.empty() || control_stack.back().kind != ControlFrame::Kind::kIf ||
                    control_stack.back().in_else || control_stack.back().end_index != idx + 1) {
                    structured_cfg_failed = true;
                    break;
                }
                std::uint32_t parent_limit = insn_count;
                if (control_stack.size() >= 2) {
                    parent_limit = control_stack[control_stack.size() - 2].end_index;
                }
                if (target > parent_limit) {
                    structured_cfg_failed = true;
                    break;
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

            if (!emit_non_branch_insn(ins)) {
                return std::nullopt;
            }
        }

        if (!structured_cfg_failed) {
            close_ended_ifs(insn_count - 1);
            if (!control_stack.empty()) {
                structured_cfg_failed = true;
            } else {
                const Operand &ret = insns.back().operands[0];
                if (!emit_return_value(ret, "invalid RETURN operand")) {
                    return std::nullopt;
                }
                body.push_back(0x0B); // end function
                structured_ok = true;
            }
        }
    }

    if (!structured_ok) {
        body.clear();
        imports.clear();
        string_pool.clear();
        uses_native_call_memory = initial_uses_mem;
        std::fill(initialized.begin(), initialized.end(), true);

        std::vector<bool> is_leader(insn_count, false);
        is_leader[0] = true;
        for (std::uint32_t idx = 0; idx < insn_count; ++idx) {
            const auto &ins = insns[idx];
            if (ins.opcode == Opcode::kJmp || ins.opcode == Opcode::kJmpT ||
                ins.opcode == Opcode::kJmpF) {
                is_leader[ins.jump_index] = true;
                if (idx + 1 < insn_count) {
                    is_leader[idx + 1] = true;
                }
            } else if ((ins.opcode == Opcode::kReturn ||
                        (resumable_mode &&
                         (ins.opcode == Opcode::kCallMethod || ins.opcode == Opcode::kCallParent ||
                          ins.opcode == Opcode::kCallStatic || ins.opcode == Opcode::kPropGet))) &&
                       idx + 1 < insn_count) {
                is_leader[idx + 1] = true;
            }
        }

        std::vector<std::uint32_t> block_of(insn_count, 0);
        std::vector<std::uint32_t> block_starts;
        for (std::uint32_t idx = 0; idx < insn_count; ++idx) {
            if (is_leader[idx]) {
                block_starts.push_back(idx);
            }
            block_of[idx] = static_cast<std::uint32_t>(block_starts.size() - 1);
        }
        const auto block_count = static_cast<std::uint32_t>(block_starts.size());
        const std::uint32_t pc_local = local_count;
        AppendLocalsHeader(body, fn.var_raw_types, fn.param_count, 1);

        if (resumable_mode) {
            body.push_back(0x20); // local.get 0 (state_ptr)
            AppendUleb128(body, 0);
            body.push_back(0x28); // i32.load offset=0 ($pc)
            body.push_back(0x02);
            AppendUleb128(body, 0);
            body.push_back(0x21); // local.set pc_local
            AppendUleb128(body, pc_local);
            for (std::uint32_t li = 0; li < orig_local_count; ++li) {
                body.push_back(0x20);
                AppendUleb128(body, 0);
                const bool is_f32 = (orig_fn.var_raw_types[li] == kRawTypeFloat);
                body.push_back(is_f32 ? 0x2A : 0x28); // f32.load / i32.load
                body.push_back(0x02);
                AppendUleb128(body, 12U + li * 4U);
                body.push_back(0x21); // local.set (li + 1)
                AppendUleb128(body, li + 1U);
            }
        }

        body.push_back(0x03); // loop $dispatch
        body.push_back(0x40); // void
        for (std::uint32_t b = 0; b < block_count; ++b) {
            body.push_back(0x02); // block
            body.push_back(0x40); // void
        }
        body.push_back(0x20); // local.get $pc
        AppendUleb128(body, pc_local);
        body.push_back(0x0E); // br_table
        AppendUleb128(body, block_count);
        for (std::uint32_t b = 0; b < block_count; ++b) {
            AppendUleb128(body, b);
        }
        AppendUleb128(body, block_count - 1);

        for (std::uint32_t b = 0; b < block_count; ++b) {
            body.push_back(0x0B); // end block $b
            const std::uint32_t start = block_starts[b];
            const std::uint32_t end = (b + 1 < block_count) ? block_starts[b + 1] : insn_count;
            for (std::uint32_t idx = start; idx < end; ++idx) {
                const auto &ins = insns[idx];
                if (ins.opcode == Opcode::kJmp) {
                    body.push_back(0x41); // i32.const target_block
                    AppendSleb128(body, static_cast<std::int32_t>(block_of[ins.jump_index]));
                    body.push_back(0x21); // local.set $pc
                    AppendUleb128(body, pc_local);
                    body.push_back(0x0C); // br $dispatch
                    AppendUleb128(body, block_count - 1 - b);
                } else if (ins.opcode == Opcode::kJmpT || ins.opcode == Opcode::kJmpF) {
                    if (!EmitConditionAsI32(body, ins.operands[0], fn.var_raw_types, initialized,
                                            &fn, &require_import)) {
                        return fail("invalid CFG branch condition operand");
                    }
                    if (ins.opcode == Opcode::kJmpF) {
                        body.push_back(0x45); // i32.eqz
                    }
                    body.push_back(0x04); // if
                    body.push_back(0x40);
                    body.push_back(0x41); // i32.const target_block
                    AppendSleb128(body, static_cast<std::int32_t>(block_of[ins.jump_index]));
                    body.push_back(0x21); // local.set $pc
                    AppendUleb128(body, pc_local);
                    body.push_back(0x0C); // br $dispatch
                    AppendUleb128(body, block_count - b);
                    body.push_back(0x0B); // end if
                } else if (ins.opcode == Opcode::kReturn) {
                    if (resumable_mode) {
                        if (fn.return_raw_type != kRawTypeNone) {
                            body.push_back(0x20); // local.get 0 (state_ptr)
                            AppendUleb128(body, 0);
                            if (!emit_return_value(ins.operands[0], "invalid CFG RETURN operand")) {
                                return std::nullopt;
                            }
                            const bool is_f32 = (fn.return_raw_type == kRawTypeFloat);
                            body.push_back(is_f32 ? 0x38 : 0x36); // f32.store / i32.store
                            body.push_back(0x02);
                            AppendUleb128(body, 4);
                        }
                        body.push_back(0x41); // i32.const 0 (COMPLETED)
                        AppendSleb128(body, 0);
                        body.push_back(0x0F); // return
                    } else {
                        if (!emit_return_value(ins.operands[0], "invalid CFG RETURN operand")) {
                            return std::nullopt;
                        }
                        body.push_back(0x0F); // return
                    }
                } else if (resumable_mode && ins.opcode == Opcode::kPropGet) {
                    if (!emit_prop_get(ins)) {
                        const std::uint32_t next_block_id =
                            (idx + 1 < insn_count) ? block_of[idx + 1] : b;
                        const char *call_reason = "unknown";
                        if (!emit_native_call(ins, false, false, true, next_block_id,
                                              &call_reason)) {
                            char buf[200]{};
                            std::snprintf(buf, sizeof(buf),
                                          "unsupported resumable prop_get (%s, bit %u, "
                                          "k=[%u,%u,%u])",
                                          call_reason, ins.bit_offset,
                                          static_cast<unsigned>(ins.operands[0].kind),
                                          static_cast<unsigned>(ins.operands[1].kind),
                                          static_cast<unsigned>(ins.operands[2].kind));
                            return fail(buf);
                        }
                    }
                } else if (resumable_mode && (ins.opcode == Opcode::kCallMethod ||
                                              ins.opcode == Opcode::kCallParent ||
                                              ins.opcode == Opcode::kCallStatic)) {
                    const bool is_stat = (ins.opcode == Opcode::kCallStatic);
                    const bool is_parent = (ins.opcode == Opcode::kCallParent);
                    const bool sync_ok = (!is_stat && !is_parent && emit_call_method(ins)) ||
                                         emit_native_call(ins, is_stat, is_parent);
                    if (!sync_ok) {
                        const std::uint32_t next_block_id =
                            (idx + 1 < insn_count) ? block_of[idx + 1] : b;
                        const char *call_reason = "unknown";
                        if (!emit_native_call(ins, is_stat, is_parent, true, next_block_id,
                                              &call_reason)) {
                            char buf[200]{};
                            std::snprintf(buf, sizeof(buf),
                                          "unsupported resumable call (%s, op=%u at bit %u, "
                                          "argc=%u, k=[%u,%u,%u])",
                                          call_reason, static_cast<unsigned>(ins.opcode),
                                          ins.bit_offset, ins.call_argc,
                                          static_cast<unsigned>(ins.operands[0].kind),
                                          static_cast<unsigned>(ins.operands[1].kind),
                                          static_cast<unsigned>(ins.operands[2].kind));
                            return fail(buf);
                        }
                    }
                } else {
                    if (!emit_non_branch_insn(ins)) {
                        return std::nullopt;
                    }
                }
            }
        }
        body.push_back(0x0B); // end loop $dispatch
        body.push_back(0x00); // unreachable
        body.push_back(0x0B); // end function
    }

    std::vector<std::uint8_t> wasm = {0x00, 0x61, 0x73, 0x6D, 0x01, 0x00, 0x00, 0x00};

    // Type section: type 0 = run(params...) -> result, types 1..K = host imports
    std::vector<std::uint8_t> type_section;
    AppendUleb128(type_section, static_cast<std::uint32_t>(1 + imports.size()));
    type_section.push_back(0x60);
    if (resumable_mode) {
        AppendUleb128(type_section, 1);
        type_section.push_back(0x7F); // state_ptr: i32
        AppendUleb128(type_section, 1);
        type_section.push_back(0x7F); // status: i32
    } else {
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
    if (uses_native_call_memory) {
        // Memory section: 1 memory, min 1 page (64 KiB)
        AppendSection(wasm, 5, {0x01, 0x00, 0x01});
    }
    // Export section: "run" -> func imports.size() (and "memory" when needed)
    std::vector<std::uint8_t> export_section;
    AppendUleb128(export_section, uses_native_call_memory ? 2U : 1U);
    export_section.push_back(0x03);
    export_section.push_back('r');
    export_section.push_back('u');
    export_section.push_back('n');
    export_section.push_back(0x00);
    AppendUleb128(export_section, static_cast<std::uint32_t>(imports.size()));
    if (uses_native_call_memory) {
        export_section.push_back(0x06);
        const char mem_name[] = "memory";
        export_section.insert(export_section.end(), mem_name, mem_name + 6);
        export_section.push_back(0x02); // mem
        export_section.push_back(0x00);
    }
    AppendSection(wasm, 7, export_section);
    // Code section
    std::vector<std::uint8_t> code_section;
    AppendUleb128(code_section, 1);
    AppendUleb128(code_section, static_cast<std::uint32_t>(body.size()));
    code_section.insert(code_section.end(), body.begin(), body.end());
    AppendSection(wasm, 10, code_section);
    if (uses_native_call_memory && !string_pool.empty()) {
        std::vector<std::uint8_t> data_section;
        AppendUleb128(data_section, 1);
        data_section.push_back(0x00); // active, memidx 0
        data_section.push_back(0x41); // i32.const kStringPoolBase
        AppendSleb128(data_section, static_cast<std::int32_t>(kStringPoolBase));
        data_section.push_back(0x0B); // end
        AppendUleb128(data_section, static_cast<std::uint32_t>(string_pool.size()));
        data_section.insert(data_section.end(), string_pool.begin(), string_pool.end());
        AppendSection(wasm, 11, data_section);
    }

    return wasm;
}

#ifdef SKYRIM_RUST_COMPILER
namespace {
std::optional<RustOperandV2> RustScalarOperand(const Operand &arg, std::uint32_t slot_count,
                                               RustTextV4 &text) {
    const auto kind = static_cast<std::uint32_t>(arg.kind);
    switch (arg.kind) {
    case ArgKind::kString: {
        if (!arg.string_value) {
            return std::nullopt;
        }
        const std::string_view value(arg.string_value);
        if (value.size() > 4096 || value.size() + 1 > sizeof(text.bytes) - text.length) {
            return std::nullopt;
        }
        const auto offset = text.length;
        std::memcpy(text.bytes + offset, arg.string_value, value.size() + 1);
        text.length += static_cast<std::uint32_t>(value.size() + 1);
        return RustOperandV2{kind, static_cast<std::int32_t>(offset)};
    }
    case ArgKind::kLocal:
        if (arg.local_index >= slot_count) {
            return std::nullopt;
        }
        return RustOperandV2{kind, static_cast<std::int32_t>(arg.local_index)};
    case ArgKind::kInt:
        return RustOperandV2{kind, arg.int_value};
    case ArgKind::kFloat:
        return RustOperandV2{kind, std::bit_cast<std::int32_t>(arg.float_bits)};
    case ArgKind::kBool:
        return RustOperandV2{kind, arg.bool_value ? 1 : 0};
    default:
        return std::nullopt;
    }
}

std::optional<RustSelfMethod> ResolveRustMethod(std::string_view type, std::string_view name) {
    if (EqualsIgnoreCase(type, "Quest")) {
        if (EqualsIgnoreCase(name, "GetStage") || EqualsIgnoreCase(name, "GetCurrentStageID")) {
            return RustSelfMethod::QuestStage;
        }
        if (EqualsIgnoreCase(name, "IsStageDone") || EqualsIgnoreCase(name, "GetStageDone")) {
            return RustSelfMethod::StageDone;
        }
        if (EqualsIgnoreCase(name, "IsCompleted")) {
            return RustSelfMethod::QuestCompleted;
        }
    }

    if (EqualsIgnoreCase(type, "GlobalVariable") && EqualsIgnoreCase(name, "GetValue")) {
        return RustSelfMethod::GlobalValue;
    }

    if ((EqualsIgnoreCase(type, "Actor") || EqualsIgnoreCase(type, "ObjectReference")) &&
        EqualsIgnoreCase(name, "GetPositionZ")) {
        return RustSelfMethod::PositionZ;
    }

    return std::nullopt;
}

std::uint8_t RustSlotType(std::uint64_t type) {
    // Type-info pointer values stay in the VM. Only their handle category crosses.
    if (IsObjectRawType(type)) {
        return kRawTypeObject;
    }
    if (IsArrayRawType(type) && ArrayElementRawType(type) == kRawTypeObject) {
        return kRawTypeObjectArray;
    }
    if (IsSupportedScalarType(type) || type == kRawTypeString ||
        (type >= kRawTypeStringArray && type <= kRawTypeBoolArray)) {
        return static_cast<std::uint8_t>(type);
    }
    return 0;
}

std::optional<RustOperandV2> RustValue(const PackedFunctionView &fn, const Operand &value,
                                       RustTextV4 &text) {
    if (value.kind == ArgKind::kMember && value.local_index >= 2 &&
        value.local_index <= INT32_MAX) {
        const auto type = RustSlotType(GetMemberRawType(fn, value.local_index).value_or(0));
        if (type >= kRawTypeObjectArray && type <= kRawTypeBoolArray) {
            return RustOperandV2{static_cast<std::uint32_t>(type) + 10U,
                                 static_cast<std::int32_t>(value.local_index)};
        }

        if (type >= kRawTypeObject && type <= kRawTypeBool) {
            return RustOperandV2{static_cast<std::uint32_t>(type) + 30U,
                                 static_cast<std::int32_t>(value.local_index)};
        }
    }
    return RustScalarOperand(value, static_cast<std::uint32_t>(fn.var_raw_types.size()), text);
}

bool EncodeRustDispatch(const PackedFunctionView &fn, const Instruction &ins, RustStepV6 &step,
                        RustTextV4 &text, NativeCallFilter filter, void *filter_data,
                        std::uint8_t &synchronous) {
    const auto &name = ins.operands[0];
    const auto &receiver = ins.operands[1];
    const auto &dst = ins.operands[2];
    if (name.kind != ArgKind::kString || !name.string_value || !*name.string_value ||
        ins.call_args.size() > 32) {
        return false;
    }
    const auto method = RustValue(fn, name, text);
    if (!method) {
        return false;
    }
    step.args[step.count++] = *method;
    NativeCallQuery query{};
    query.fn_name = name.string_value;
    if ((receiver.kind == ArgKind::kMember && receiver.local_index == 0) ||
        (receiver.kind == ArgKind::kString && receiver.string_value &&
         EqualsIgnoreCase(receiver.string_value, "self"))) {
        query.receiver_is_self = true;
        query.class_name = fn.object_name;
        step.args[step.count++] = {18, 0};
    } else if (receiver.kind == ArgKind::kMember && receiver.local_index >= 2 &&
               receiver.local_index <= INT32_MAX) {
        query.member_index = receiver.local_index;
        step.args[step.count++] = {18, static_cast<std::int32_t>(receiver.local_index)};
    } else if (receiver.kind == ArgKind::kLocal && receiver.local_index < fn.var_raw_types.size() &&
               IsObjectRawType(fn.var_raw_types[receiver.local_index])) {
        query.member_index = receiver.local_index;
        if (receiver.local_index < fn.var_type_names.size()) {
            query.class_name = fn.var_type_names[receiver.local_index];
        }
        step.args[step.count++] = {6, static_cast<std::int32_t>(receiver.local_index)};
    } else {
        return false;
    }
    if (dst.kind == ArgKind::kNone && ins.opcode == Opcode::kCallMethod) {
        step.args[step.count++] = {0, 0};
    } else {
        const auto value = RustValue(fn, dst, text);
        if (!value) {
            return false;
        }
        step.args[step.count++] = *value;
    }
    for (const auto &arg : ins.call_args) {
        const auto value = RustValue(fn, arg, text);
        if (!value) {
            return false;
        }
        step.args[step.count++] = *value;
    }
    if (ins.opcode == Opcode::kCallMethod && filter) {
        synchronous = filter(filter_data, query) ? 1 : 0;
    }
    return true;
}

bool EncodeRustHost(const PackedFunctionView &fn, const Instruction &ins, RustStepV6 &step,
                    RustTextV4 &text) {
    const auto &name = ins.operands[0];
    const auto &receiver = ins.operands[1];
    const auto &dst = ins.operands[2];
    const bool self = (receiver.kind == ArgKind::kMember && receiver.local_index == 0) ||
                      (receiver.kind == ArgKind::kString && receiver.string_value != nullptr &&
                       EqualsIgnoreCase(receiver.string_value, "self"));
    if (!self || name.kind != ArgKind::kString || name.string_value == nullptr ||
        !*name.string_value) {
        return false;
    }

    const auto slots = static_cast<std::uint32_t>(fn.var_raw_types.size());
    if (ins.opcode == Opcode::kPropSet) {
        const auto property = RustScalarOperand(name, slots, text);
        const auto value = RustScalarOperand(dst, slots, text);
        if (!property || !value) {
            return false;
        }
        step.args[0] = *property;
        step.args[1] = *value;
        step.count = 2;
        return true;
    }

    if (dst.kind != ArgKind::kLocal || dst.local_index >= fn.var_raw_types.size() ||
        ins.call_args.size() > 1) {
        return false;
    }

    // Reads use numeric metadata only.
    if (ins.opcode == Opcode::kPropGet) {
        step.args[0] = {kRustPropertyHash,
                        std::bit_cast<std::int32_t>(Fnv1aLower32(name.string_value))};
    } else {
        const auto method = ResolveRustMethod(fn.object_name, name.string_value);
        if (!method) {
            return false;
        }
        step.args[0] = {kRustMethod, static_cast<std::int32_t>(*method)};
    }

    step.args[1] = {static_cast<std::uint32_t>(ArgKind::kLocal),
                    static_cast<std::int32_t>(dst.local_index)};
    step.count = 2;
    if (!ins.call_args.empty()) {
        const auto arg = RustScalarOperand(ins.call_args.front(), slots, text);
        if (!arg) {
            return false;
        }
        step.args[step.count++] = *arg;
    }

    return true;
}

std::optional<std::vector<std::uint8_t>> CompileRustProgram(const PackedFunctionView &fn,
                                                            bool resumable, NativeCallFilter filter,
                                                            void *filter_data) {
    if (fn.param_count > fn.var_raw_types.size() || fn.var_raw_types.size() > 256 ||
        !RustSlotType(fn.return_raw_type)) {
        return std::nullopt;
    }

    RustCallPolicyV7 policy{};
    auto text = std::make_unique<RustTextV4>();
    auto storage = std::make_unique<RustProgramV6>();
    auto &input = *storage;
    input.slot_count = static_cast<std::uint32_t>(fn.var_raw_types.size());
    for (std::size_t i = 0; i < fn.var_raw_types.size(); ++i) {
        const auto type = fn.var_raw_types[i];
        if (!RustSlotType(type)) {
            return std::nullopt;
        }

        input.types[i] = RustSlotType(type);
    }

    std::vector<Instruction> body;
    if (!DecodeInstructions(fn, body, nullptr) || body.size() > std::size(input.steps)) {
        return std::nullopt;
    }

    input.step_count = static_cast<std::uint32_t>(body.size());
    for (std::size_t i = 0; i < body.size(); ++i) {
        const auto &ins = body[i];
        auto &step = input.steps[i];
        step.opcode = static_cast<std::uint32_t>(ins.opcode);
        if (ins.operand_count > std::size(step.args)) {
            return std::nullopt;
        }

        if (ins.opcode == Opcode::kCallMethod || ins.opcode == Opcode::kPropGet ||
            ins.opcode == Opcode::kPropSet) {
            const auto &dst = ins.operands[2];
            const bool array_get = ins.opcode == Opcode::kPropGet && dst.kind == ArgKind::kLocal &&
                                   dst.local_index < fn.var_raw_types.size() &&
                                   IsArrayRawType(fn.var_raw_types[dst.local_index]);
            if (!array_get && EncodeRustHost(fn, ins, step, *text)) {
                continue;
            }
            if (!resumable) {
                return std::nullopt;
            }
            step.count = 0;
            if (!EncodeRustDispatch(fn, ins, step, *text, filter, filter_data,
                                    policy.synchronous[i])) {
                return std::nullopt;
            }
            continue;
        }

        const bool call = ins.opcode == Opcode::kCallStatic || ins.opcode == Opcode::kCallParent;
        if (call && ins.call_args.size() > 32) {
            return std::nullopt;
        }
        for (std::uint32_t j = 0; j < ins.operand_count; ++j) {
            if (call && j + 1 == ins.operand_count && ins.operands[j].kind == ArgKind::kNone) {
                step.args[step.count++] = {0, 0};
                continue;
            }
            const auto arg = RustValue(fn, ins.operands[j], *text);
            if (!arg) {
                return std::nullopt;
            }
            step.args[step.count++] = *arg;
        }

        if (call) {
            const bool is_static = ins.opcode == Opcode::kCallStatic;
            const auto &name = ins.operands[is_static ? 1 : 0];
            const auto &first = ins.operands[0];
            if (first.kind != ArgKind::kString || name.kind != ArgKind::kString ||
                !*first.string_value || !*name.string_value) {
                return std::nullopt;
            }
            for (const auto &value : ins.call_args) {
                const auto arg = RustValue(fn, value, *text);
                if (!arg) {
                    return std::nullopt;
                }
                step.args[step.count++] = *arg;
            }
            if (filter != nullptr) {
                NativeCallQuery query{};
                query.is_static = is_static;
                query.is_parent = !is_static;
                query.receiver_is_self = !is_static;
                query.class_name =
                    is_static ? std::string_view(first.string_value) : fn.object_name;
                query.fn_name = name.string_value;
                policy.synchronous[i] = filter(filter_data, query) ? 1 : 0;
            }
        }

        if (ins.opcode == Opcode::kJmp || ins.opcode == Opcode::kJmpT ||
            ins.opcode == Opcode::kJmpF) {
            // The decoder already resolved the bit address to an instruction index.
            step.args[step.count++] = {static_cast<std::uint32_t>(ArgKind::kInt),
                                       static_cast<std::int32_t>(ins.jump_index)};
        }
    }

    auto output = std::make_unique<RustOutputV2>();
    const auto result_type = RustSlotType(fn.return_raw_type);
    const auto length = resumable
                            ? skyrim_compile_resumable_v7(7, &input, output.get(), fn.param_count,
                                                          result_type, text.get(), &policy)
                            : skyrim_compile_program_v6(6, &input, output.get(), fn.param_count,
                                                        result_type, text.get(), 0);
    if (length == -1) {
        return std::nullopt;
    }

    if (length <= 0 || static_cast<std::size_t>(length) > sizeof(output->bytes)) {
        throw std::runtime_error("Rust program generation failed");
    }

    return std::vector<std::uint8_t>(output->bytes, output->bytes + length);
}
} // namespace

std::optional<std::vector<std::uint8_t>> TranslateRustScalar(const PackedFunctionView &fn) {
    return CompileRustProgram(fn, false, nullptr, nullptr);
}

std::optional<ResumablePlan> TranslateRustResumable(const PackedFunctionView &fn,
                                                    NativeCallFilter native_filter,
                                                    void *native_filter_user_data) {
    auto wasm = CompileRustProgram(fn, true, native_filter, native_filter_user_data);
    if (!wasm) {
        return std::nullopt;
    }
    ResumablePlan plan{};
    plan.wasm = std::move(*wasm);
    plan.local_count = static_cast<std::uint32_t>(fn.var_raw_types.size());
    plan.var_raw_types.assign(fn.var_raw_types.begin(), fn.var_raw_types.end());
    return plan;
}
#endif

std::optional<std::vector<std::uint8_t>> TranslatePackedFunction(const PackedFunctionView &fn,
                                                                 std::string *reject_reason,
                                                                 NativeCallFilter native_filter,
                                                                 void *native_filter_user_data) {
    return TranslatePackedInternal(fn, reject_reason, native_filter, native_filter_user_data,
                                   false);
}

std::optional<ResumablePlan> TranslateResumableFunction(const PackedFunctionView &fn,
                                                        std::string *reject_reason,
                                                        NativeCallFilter native_filter,
                                                        void *native_filter_user_data) {
    auto wasm =
        TranslatePackedInternal(fn, reject_reason, native_filter, native_filter_user_data, true);
    if (!wasm.has_value()) {
        return std::nullopt;
    }
    ResumablePlan plan{};
    plan.wasm = std::move(*wasm);
    plan.state_ptr = 1028;
    plan.local_count = static_cast<std::uint32_t>(fn.var_raw_types.size());
    plan.var_raw_types.assign(fn.var_raw_types.begin(), fn.var_raw_types.end());
    return plan;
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
                        std::span<const std::uint64_t> var_raw_types, std::uint16_t param_count,
                        std::uint32_t extra_i32_locals = 0) {
    std::vector<std::pair<std::uint32_t, std::uint8_t>> local_groups;
    for (std::size_t i = param_count; i < var_raw_types.size(); ++i) {
        const std::uint8_t vt = WasmValType(var_raw_types[i]);
        if (!local_groups.empty() && local_groups.back().second == vt) {
            ++local_groups.back().first;
        } else {
            local_groups.emplace_back(1, vt);
        }
    }
    if (extra_i32_locals > 0) {
        if (!local_groups.empty() && local_groups.back().second == 0x7F) {
            local_groups.back().first += extra_i32_locals;
        } else {
            local_groups.emplace_back(extra_i32_locals, 0x7F);
        }
    }
    AppendUleb128(body, static_cast<std::uint32_t>(local_groups.size()));
    for (const auto &[count, vt] : local_groups) {
        AppendUleb128(body, count);
        body.push_back(vt);
    }
}

} // namespace skyrim_wasm::runtime
