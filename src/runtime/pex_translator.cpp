#include "pex_translator.h"
#include "rust_bridge.h"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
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
constexpr std::uint64_t kRawTypeBoolArray = 15;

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

constexpr std::size_t kRustMaxSlots = 2048;
constexpr std::size_t kRustMaxInstructions = 16384;
constexpr std::size_t kRustTextLimit = 28672;

std::optional<RustOperandV8> AppendRustText(std::string_view value,
                                            std::vector<std::uint8_t> &text) {
    if (value.size() > 4096 || value.size() + 1 > kRustTextLimit - text.size()) {
        return std::nullopt;
    }
    const auto offset = text.size();
    text.insert(text.end(), reinterpret_cast<const std::uint8_t *>(value.data()),
                reinterpret_cast<const std::uint8_t *>(value.data()) + value.size());
    text.push_back(0);
    return RustOperandV8{static_cast<std::uint32_t>(ArgKind::kString),
                         static_cast<std::int32_t>(offset)};
}

std::optional<RustOperandV8> RustScalarOperand(const Operand &arg, std::uint32_t slot_count,
                                               std::vector<std::uint8_t> &text) {
    const auto kind = static_cast<std::uint32_t>(arg.kind);
    switch (arg.kind) {
    case ArgKind::kNone:
        return RustOperandV8{19, 0};
    case ArgKind::kString: {
        if (!arg.string_value) {
            return std::nullopt;
        }
        return AppendRustText(std::string_view(arg.string_value), text);
    }
    case ArgKind::kLocal:
        if (arg.local_index >= slot_count) {
            return std::nullopt;
        }
        return RustOperandV8{kind, static_cast<std::int32_t>(arg.local_index)};
    case ArgKind::kInt:
        return RustOperandV8{kind, arg.int_value};
    case ArgKind::kFloat:
        return RustOperandV8{kind, std::bit_cast<std::int32_t>(arg.float_bits)};
    case ArgKind::kBool:
        return RustOperandV8{kind, arg.bool_value ? 1 : 0};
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

std::optional<std::uint8_t> RustSlotType(std::uint64_t type) {
    if (type == kRawTypeNone) {
        return static_cast<std::uint8_t>(kRawTypeNone);
    }
    // Type-info pointer values stay in the VM. Only their handle category crosses.
    if (IsObjectRawType(type)) {
        return static_cast<std::uint8_t>(kRawTypeObject);
    }
    if (IsArrayRawType(type) && ArrayElementRawType(type) == kRawTypeObject) {
        return static_cast<std::uint8_t>(kRawTypeObjectArray);
    }
    if (IsSupportedScalarType(type) || type == kRawTypeString ||
        (type >= kRawTypeStringArray && type <= kRawTypeBoolArray)) {
        return static_cast<std::uint8_t>(type);
    }
    return std::nullopt;
}

std::optional<RustOperandV8> RustValue(const PackedFunctionView &fn, const Operand &value,
                                       std::vector<std::uint8_t> &text) {
    if (value.kind == ArgKind::kMember) {
        if (value.local_index == 0) {
            // Read-only `self` object (CodeTasklet::MEMBER_SELF_INDEX).
            return RustOperandV8{31U, 0};
        }
        if (value.local_index == 1) {
            // Script `::State` string (CodeTasklet::MEMBER_STATE_INDEX).
            return RustOperandV8{32U, 1};
        }
        if (value.local_index >= 2 && value.local_index <= INT32_MAX) {
            const auto member_raw = GetMemberRawType(fn, value.local_index);
            const auto type = member_raw ? RustSlotType(*member_raw) : std::nullopt;
            if (type && *type >= kRawTypeObjectArray && *type <= kRawTypeBoolArray) {
                return RustOperandV8{static_cast<std::uint32_t>(*type) + 10U,
                                     static_cast<std::int32_t>(value.local_index)};
            }

            if (type && *type >= kRawTypeObject && *type <= kRawTypeBool) {
                return RustOperandV8{static_cast<std::uint32_t>(*type) + 30U,
                                     static_cast<std::int32_t>(value.local_index)};
            }
        }
    }
    return RustScalarOperand(value, static_cast<std::uint32_t>(fn.var_raw_types.size()), text);
}

bool EncodeRustDispatch(const PackedFunctionView &fn, const Instruction &ins,
                        std::vector<RustOperandV8> &args, std::vector<std::uint8_t> &text,
                        NativeCallFilter filter, void *filter_data, std::uint8_t &synchronous) {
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
    args.push_back(*method);
    NativeCallQuery query{};
    query.fn_name = name.string_value;
    if ((receiver.kind == ArgKind::kMember && receiver.local_index == 0) ||
        (receiver.kind == ArgKind::kString && receiver.string_value &&
         EqualsIgnoreCase(receiver.string_value, "self"))) {
        query.receiver_is_self = true;
        query.class_name = fn.object_name;
        args.push_back({18, 0});
    } else if (receiver.kind == ArgKind::kMember && receiver.local_index >= 2 &&
               receiver.local_index <= INT32_MAX) {
        query.member_index = receiver.local_index;
        args.push_back({18, static_cast<std::int32_t>(receiver.local_index)});
    } else if (receiver.kind == ArgKind::kLocal && receiver.local_index < fn.var_raw_types.size() &&
               IsObjectRawType(fn.var_raw_types[receiver.local_index])) {
        query.receiver_is_local = true;
        if (receiver.local_index < fn.var_type_names.size()) {
            query.class_name = fn.var_type_names[receiver.local_index];
        }
        args.push_back({6, static_cast<std::int32_t>(receiver.local_index)});
    } else {
        return false;
    }
    if (dst.kind == ArgKind::kNone && ins.opcode == Opcode::kCallMethod) {
        args.push_back({0, 0});
    } else {
        const auto value = RustValue(fn, dst, text);
        if (!value) {
            return false;
        }
        args.push_back(*value);
    }
    for (const auto &arg : ins.call_args) {
        const auto value = RustValue(fn, arg, text);
        if (!value) {
            return false;
        }
        args.push_back(*value);
    }
    if (ins.opcode == Opcode::kPropSet && filter != nullptr) {
        // Property writes always emit synchronous host_prop_set, which only handles
        // auto-properties and GlobalVariable.Value. Reject non-auto setters so the VM runs them.
        query.is_prop_set = true;
        if (!filter(filter_data, query)) {
            return false;
        }
    }
    if (ins.opcode == Opcode::kCallMethod && filter) {
        synchronous = filter(filter_data, query) ? 1 : 0;
    }
    return true;
}

bool EncodeRustHost(const PackedFunctionView &fn, const Instruction &ins,
                    std::vector<RustOperandV8> &args, std::vector<std::uint8_t> &text,
                    NativeCallFilter filter, void *filter_data) {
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
        if (filter != nullptr) {
            NativeCallQuery query{};
            query.is_prop_set = true;
            query.receiver_is_self = true;
            query.class_name = fn.object_name;
            query.fn_name = name.string_value;
            if (!filter(filter_data, query)) {
                return false;
            }
        }
        const auto property = RustScalarOperand(name, slots, text);
        const auto value = RustValue(fn, dst, text);
        if (!property || !value) {
            return false;
        }
        args.push_back(*property);
        args.push_back(*value);
        return true;
    }

    if (dst.kind != ArgKind::kLocal || dst.local_index >= fn.var_raw_types.size() ||
        ins.call_args.size() > 1) {
        return false;
    }

    // Reads use numeric metadata only.
    if (ins.opcode == Opcode::kPropGet) {
        if (filter != nullptr) {
            NativeCallQuery query{};
            query.is_prop_get = true;
            query.receiver_is_self = true;
            query.class_name = fn.object_name;
            query.fn_name = name.string_value;
            if (!filter(filter_data, query)) {
                return false;
            }
        }
        args.push_back(
            {kRustPropertyHash, std::bit_cast<std::int32_t>(Fnv1aLower32(name.string_value))});
    } else {
        const auto method = ResolveRustMethod(fn.object_name, name.string_value);
        if (!method) {
            return false;
        }
        args.push_back({kRustMethod, static_cast<std::int32_t>(*method)});
    }

    args.push_back(
        {static_cast<std::uint32_t>(ArgKind::kLocal), static_cast<std::int32_t>(dst.local_index)});
    if (!ins.call_args.empty()) {
        const auto arg = RustScalarOperand(ins.call_args.front(), slots, text);
        if (!arg) {
            return false;
        }
        args.push_back(*arg);
    }

    return true;
}

std::optional<std::vector<std::uint8_t>>
CompileRustProgram(const PackedFunctionView &fn, bool resumable, NativeCallFilter filter,
                   void *filter_data, std::string *reject_reason,
                   std::vector<std::uint32_t> *out_step_bit_offsets = nullptr,
                   bool *out_first_step_suspends = nullptr) {
    auto fail = [&](const char *msg) -> std::optional<std::vector<std::uint8_t>> {
        if (reject_reason != nullptr) {
            *reject_reason = msg;
        }
        return std::nullopt;
    };

    const auto result_slot = RustSlotType(fn.return_raw_type);
    if (fn.param_count > fn.var_raw_types.size() || fn.var_raw_types.size() > kRustMaxSlots ||
        !result_slot.has_value()) {
        return fail("unsupported signature or variable count");
    }

    std::vector<std::uint8_t> slot_types;
    slot_types.reserve(fn.var_raw_types.size());
    for (std::size_t i = 0; i < fn.var_raw_types.size(); ++i) {
        const auto type = RustSlotType(fn.var_raw_types[i]);
        if (!type.has_value() || (i < fn.param_count && *type == kRawTypeNone)) {
            return fail("unsupported local or parameter type");
        }
        slot_types.push_back(*type);
    }

    std::vector<Instruction> body;
    if (!DecodeInstructions(fn, body, reject_reason)) {
        return std::nullopt;
    }
    if (body.size() > kRustMaxInstructions) {
        return fail("instruction count exceeds Rust limit");
    }

    std::vector<RustStepV8> steps;
    steps.reserve(body.size());
    std::vector<RustOperandV8> args;
    args.reserve(body.size() * 3);
    std::vector<std::uint8_t> text;
    std::vector<std::uint8_t> sync_flags(resumable ? body.size() : 0, 0);
    bool first_step_suspends = false;

    for (std::size_t i = 0; i < body.size(); ++i) {
        const auto &ins = body[i];
        const auto arg_start = args.size();
        const auto text_start = text.size();

        if (ins.opcode == Opcode::kCallMethod || ins.opcode == Opcode::kPropGet ||
            ins.opcode == Opcode::kPropSet) {
            const auto &dst = ins.operands[2];
            const bool array_get = ins.opcode == Opcode::kPropGet && dst.kind == ArgKind::kLocal &&
                                   dst.local_index < fn.var_raw_types.size() &&
                                   IsArrayRawType(fn.var_raw_types[dst.local_index]);
            if (!array_get && EncodeRustHost(fn, ins, args, text, filter, filter_data)) {
                steps.push_back({static_cast<std::uint32_t>(ins.opcode),
                                 static_cast<std::uint32_t>(arg_start),
                                 static_cast<std::uint32_t>(args.size() - arg_start)});
                continue;
            }
            args.resize(arg_start);
            text.resize(text_start);
            if (!resumable) {
                return fail("method or property dispatch requires resumable mode");
            }
            if (!EncodeRustDispatch(fn, ins, args, text, filter, filter_data, sync_flags[i])) {
                return fail("unsupported method or property dispatch");
            }
            if (i == 0 && (ins.opcode == Opcode::kPropGet || sync_flags[i] == 0)) {
                first_step_suspends = true;
            }
            steps.push_back({static_cast<std::uint32_t>(ins.opcode),
                             static_cast<std::uint32_t>(arg_start),
                             static_cast<std::uint32_t>(args.size() - arg_start)});
            continue;
        }

        const bool call = ins.opcode == Opcode::kCallStatic || ins.opcode == Opcode::kCallParent;
        if (call && ins.call_args.size() > 32) {
            return fail("call argument count exceeds Rust limit");
        }
        for (std::uint32_t j = 0; j < ins.operand_count; ++j) {
            const bool discard_none =
                ((call && j + 1 == ins.operand_count) ||
                 (ins.opcode == Opcode::kReturn && fn.return_raw_type == kRawTypeNone)) &&
                ins.operands[j].kind == ArgKind::kNone;
            if (discard_none) {
                args.push_back({0, 0});
                continue;
            }
            const auto arg = RustValue(fn, ins.operands[j], text);
            if (!arg) {
                return fail("unsupported operand");
            }
            args.push_back(*arg);
        }

        if (ins.opcode == Opcode::kCast && ins.operand_count == 2 &&
            ins.operands[1].kind != ArgKind::kNone) {
            const auto &dst = ins.operands[0];
            std::string_view target_type_name;
            bool dst_is_object = false;
            if (dst.kind == ArgKind::kLocal && dst.local_index < fn.var_raw_types.size() &&
                IsObjectRawType(fn.var_raw_types[dst.local_index])) {
                dst_is_object = true;
                if (dst.local_index < fn.var_type_names.size()) {
                    target_type_name = fn.var_type_names[dst.local_index];
                }
            } else if (dst.kind == ArgKind::kMember && dst.local_index >= 2) {
                const auto member_raw = GetMemberRawType(fn, dst.local_index);
                if (member_raw && IsObjectRawType(*member_raw)) {
                    dst_is_object = true;
                    const std::size_t idx = static_cast<std::size_t>(dst.local_index - 2);
                    if (idx < fn.member_type_names.size()) {
                        target_type_name = fn.member_type_names[idx];
                    }
                }
            }
            if (dst_is_object) {
                if (target_type_name.empty()) {
                    return fail("missing object cast target type name");
                }
                const auto type_arg = AppendRustText(target_type_name, text);
                if (!type_arg) {
                    return fail("object cast target type name too long");
                }
                args.push_back(*type_arg);
            }
        }

        if (ins.opcode == Opcode::kArrayCreate && ins.operand_count == 2) {
            const auto &dst = ins.operands[0];
            std::uint64_t dst_raw = 0;
            std::string_view elem_type_name;
            if (dst.kind == ArgKind::kLocal && dst.local_index < fn.var_raw_types.size()) {
                dst_raw = fn.var_raw_types[dst.local_index];
                if (dst.local_index < fn.var_type_names.size()) {
                    elem_type_name = fn.var_type_names[dst.local_index];
                }
            } else if (dst.kind == ArgKind::kMember && dst.local_index >= 2) {
                if (const auto member_raw = GetMemberRawType(fn, dst.local_index)) {
                    dst_raw = *member_raw;
                }
                const std::size_t idx = static_cast<std::size_t>(dst.local_index - 2);
                if (idx < fn.member_type_names.size()) {
                    elem_type_name = fn.member_type_names[idx];
                }
            }
            if (dst_raw >= 16 && (dst_raw & 1ULL) == 1ULL &&
                !EqualsIgnoreCase(elem_type_name, "Form")) {
                return fail("typed object array creation requires VM");
            }
        }

        if (call) {
            const bool is_static = ins.opcode == Opcode::kCallStatic;
            const auto &name = ins.operands[is_static ? 1 : 0];
            const auto &first = ins.operands[0];
            if (first.kind != ArgKind::kString || name.kind != ArgKind::kString ||
                !*first.string_value || !*name.string_value) {
                return fail("invalid call target name");
            }
            for (const auto &value : ins.call_args) {
                const auto arg = RustValue(fn, value, text);
                if (!arg) {
                    return fail("unsupported call argument");
                }
                args.push_back(*arg);
            }
            if (filter != nullptr) {
                NativeCallQuery query{};
                query.is_static = is_static;
                query.is_parent = !is_static;
                query.receiver_is_self = !is_static;
                query.class_name =
                    is_static ? std::string_view(first.string_value) : fn.object_name;
                query.fn_name = name.string_value;
                const bool sync = filter(filter_data, query);
                if (!resumable && !sync) {
                    return fail("call requires resumable suspension");
                }
                if (resumable) {
                    sync_flags[i] = sync ? 1 : 0;
                }
            }
            if (resumable && i == 0 && sync_flags[i] == 0) {
                first_step_suspends = true;
            }
        }

        if (ins.opcode == Opcode::kJmp || ins.opcode == Opcode::kJmpT ||
            ins.opcode == Opcode::kJmpF) {
            // The decoder already resolved the bit address to an instruction index.
            args.push_back({static_cast<std::uint32_t>(ArgKind::kInt),
                            static_cast<std::int32_t>(ins.jump_index)});
        }

        steps.push_back({static_cast<std::uint32_t>(ins.opcode),
                         static_cast<std::uint32_t>(arg_start),
                         static_cast<std::uint32_t>(args.size() - arg_start)});
    }

    RustProgramV8 input{};
    input.slot_types = slot_types.empty() ? nullptr : slot_types.data();
    input.steps = steps.empty() ? nullptr : steps.data();
    input.args = args.empty() ? nullptr : args.data();
    input.text = text.empty() ? nullptr : text.data();
    input.sync_flags = (resumable && !sync_flags.empty()) ? sync_flags.data() : nullptr;
    input.slot_count = static_cast<std::uint32_t>(slot_types.size());
    input.parameter_count = fn.param_count;
    input.step_count = static_cast<std::uint32_t>(steps.size());
    input.arg_count = static_cast<std::uint32_t>(args.size());
    input.text_len = static_cast<std::uint32_t>(text.size());
    input.result_type = *result_slot;
    input.mode = resumable ? 1 : 0;
    input.reserved = 0;

    RustCompileBuffer out_buf{};
    const auto status = skyrim_compile_program_v8(8, &input, &out_buf);
    if (status == -1) {
        return fail("Rust compiler rejected function");
    }
    if (status != 0 || out_buf.ptr == nullptr || out_buf.len == 0) {
        skyrim_compile_buffer_free_v8(out_buf);
        throw std::runtime_error("Rust program generation failed");
    }

    std::vector<std::uint8_t> wasm;
    try {
        wasm.assign(out_buf.ptr, out_buf.ptr + out_buf.len);
    } catch (...) {
        skyrim_compile_buffer_free_v8(out_buf);
        throw;
    }
    skyrim_compile_buffer_free_v8(out_buf);
    if (out_step_bit_offsets != nullptr) {
        out_step_bit_offsets->clear();
        out_step_bit_offsets->reserve(body.size());
        for (const auto &ins : body) {
            out_step_bit_offsets->push_back(ins.bit_offset);
        }
    }
    if (out_first_step_suspends != nullptr) {
        *out_first_step_suspends = first_step_suspends;
    }
    return wasm;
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

std::optional<std::vector<std::uint8_t>> TranslateRustScalar(const PackedFunctionView &fn,
                                                             NativeCallFilter native_filter,
                                                             void *native_filter_user_data,
                                                             std::string *reject_reason) {
    return CompileRustProgram(fn, false, native_filter, native_filter_user_data, reject_reason);
}

std::optional<ResumablePlan> TranslateRustResumable(const PackedFunctionView &fn,
                                                    NativeCallFilter native_filter,
                                                    void *native_filter_user_data,
                                                    std::string *reject_reason) {
    std::vector<std::uint32_t> step_bit_offsets;
    bool first_step_suspends = false;
    auto wasm = CompileRustProgram(fn, true, native_filter, native_filter_user_data, reject_reason,
                                   &step_bit_offsets, &first_step_suspends);
    if (!wasm) {
        return std::nullopt;
    }
    ResumablePlan plan{};
    plan.wasm = std::move(*wasm);
    plan.local_count = static_cast<std::uint32_t>(fn.var_raw_types.size());
    plan.var_raw_types.assign(fn.var_raw_types.begin(), fn.var_raw_types.end());
    plan.step_bit_offsets = std::move(step_bit_offsets);
    plan.first_step_suspends = first_step_suspends;
    return plan;
}

} // namespace skyrim_wasm::runtime
